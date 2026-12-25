#include "daemon.hpp"

#include <cerrno>
#include <cmath>
#include <cstring>
#include <filesystem>

#include <fcntl.h>
#include <glib-unix.h>
#include <sys/file.h>
#include <unistd.h>

#include "common.hpp"

namespace pcpower {

PowerDaemon::PowerDaemon(DaemonOptions options) : options_(std::move(options)) {
    now_fn_ = options_.now_fn ? std::move(options_.now_fn) : std::function<double()>(wall_time);
    mono_fn_ = options_.mono_fn ? std::move(options_.mono_fn)
                                : std::function<double()>(monotonic_time);
    const auto no_indicator = env_string("PC_POWER_NO_INDICATOR");
    use_indicator_ = options_.use_indicator && !(no_indicator && *no_indicator == "1");
    spawn_dashboard_ = options_.spawn_dashboard;
    ensure_runtime_dir();
    acquire_lock();
    try {
        config_ = load_config(options_.config_path);
        config_mtime_ = config_mtime(options_.config_path);
        storage_ = std::make_unique<PowerStorage>(db_path());
        sampler_ = options_.sampler ? std::move(options_.sampler)
                                    : std::make_unique<PowerSampler>(config_, true);
        if (options_.prune_on_start) {
            const int removed = storage_->prune(static_cast<int64_t>(now_fn_()), 400);
            if (removed > 0) log_info(str_printf("%d eski dakika kovası temizlendi", removed));
        }
    } catch (...) {
        release_lock();
        throw;
    }
}

PowerDaemon::~PowerDaemon() { cleanup(); }

void PowerDaemon::acquire_lock() {
    const std::filesystem::path lock_file = lock_path();
    std::error_code ec;
    if (!lock_file.parent_path().empty()) std::filesystem::create_directories(lock_file.parent_path(), ec);
    lock_fd_ = ::open(lock_file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lock_fd_ < 0) {
        throw std::runtime_error(str_printf("Kilit dosyası açılamadı (%s): %s",
                                            lock_file.c_str(), std::strerror(errno)));
    }
    if (::flock(lock_fd_, LOCK_EX | LOCK_NB) != 0) {
        const int saved = errno;
        ::close(lock_fd_);
        lock_fd_ = -1;
        if (saved == EWOULDBLOCK || saved == EAGAIN) {
            throw AlreadyRunningError("PC Güç İzleme arka plan servisi zaten çalışıyor");
        }
        throw std::runtime_error(str_printf("Kilit alınamadı: %s", std::strerror(saved)));
    }
    const std::string pid = std::to_string(getpid()) + "\n";
    [[maybe_unused]] const int truncate_rc = ::ftruncate(lock_fd_, 0);
    [[maybe_unused]] const ssize_t write_rc = ::write(lock_fd_, pid.data(), pid.size());
}

void PowerDaemon::release_lock() {
    if (lock_fd_ < 0) return;
    (void)::flock(lock_fd_, LOCK_UN);
    ::close(lock_fd_);
    lock_fd_ = -1;
}

void PowerDaemon::prepare() {
    if (!use_indicator_ || indicator_ != nullptr) return;
    try {
        indicator_ = std::make_unique<Indicator>(
            [this](bool settings) { open_dashboard(settings); },
            [this]() { request_quit(); });
        if (!indicator_->start()) {
            indicator_.reset();
            log_error("Üst çubuk simgesi başlatılamadı; veri toplama devam ediyor");
        }
    } catch (const std::exception& exc) {
        indicator_.reset();
        log_error(std::string("Üst çubuk simgesi başlatılamadı: ") + exc.what());
    }
}

void PowerDaemon::install_signals() {
    signal_sources_.push_back(g_unix_signal_add(SIGTERM, on_signal, this));
    signal_sources_.push_back(g_unix_signal_add(SIGINT, on_signal, this));
}

gboolean PowerDaemon::on_signal(gpointer data) {
    static_cast<PowerDaemon*>(data)->request_quit();
    return G_SOURCE_REMOVE;
}

gboolean PowerDaemon::on_timeout(gpointer data) {
    auto* self = static_cast<PowerDaemon*>(data);
    if (self->stopping_) return G_SOURCE_REMOVE;
    self->safe_tick();
    return self->stopping_ ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
}

void PowerDaemon::request_quit() {
    stopping_ = true;
    if (loop_ != nullptr) g_main_loop_quit(loop_);
}

void PowerDaemon::maybe_reload_config() {
    const auto mtime = config_mtime(options_.config_path);
    if (!mtime.has_value()) return;
    if (config_mtime_.has_value() && *mtime == *config_mtime_) return;
    const Config new_config = load_config(options_.config_path);
    config_mtime_ = config_mtime(options_.config_path).value_or(*mtime);
    if (new_config != config_) {
        config_ = new_config;
        if (sampler_) sampler_->update_config(config_);
        log_info(str_printf("Yapılandırma yenilendi (tarife=%.4f TL/kWh, panel W=%s)",
                            config_.tariff_try_per_kwh,
                            config_.panel_show_watts ? "true" : "false"));
    }
}

State PowerDaemon::tick() {
    const double now = now_fn_();
    const double mono = mono_fn_();
    maybe_reload_config();
    const Sample sample = sampler_->read(now, mono);
    if (has_last_mono_) {
        const double dt = mono - last_mono_;
        if (dt > 0.0 && dt <= 10.0) {
            storage_->record_sample(now, sample.powers, dt);
        } else if (dt > 10.0) {
            log_warn(str_printf("Örnekleme aralığı atlandı (%.1f sn); bu aralık için enerji yazılmadı",
                                dt));
        }
    }
    last_mono_ = mono;
    has_last_mono_ = true;

    const int64_t minute = static_cast<int64_t>(std::floor(now / 60.0));
    if (!charts_valid_ || charts_minute_ != minute || (mono - charts_mono_) >= 15.0) {
        charts_.hours = storage_->hourly_series(static_cast<int64_t>(now), 24);
        charts_.days = storage_->daily_series(static_cast<int64_t>(now), 14);
        charts_minute_ = minute;
        charts_mono_ = mono;
        charts_valid_ = true;
    }

    const PeriodTotals totals =
        compute_totals(*storage_, static_cast<int64_t>(now), config_.tariff_try_per_kwh);
    State state = build_state(sample, config_, totals, charts_, now);
    write_text_atomic(state_path(), state_to_json(state), 0644);
    if (indicator_) {
        try {
            indicator_->update(&state);
        } catch (const std::exception& exc) {
            log_error(std::string("Tray menüsü/etiketi güncellenemedi: ") + exc.what());
        }
    }
    return state;
}

void PowerDaemon::safe_tick() {
    try {
        tick();
    } catch (const std::exception& exc) {
        log_error(std::string("Örnekleme turu başarısız; sonraki turda yeniden denenecek: ") +
                  exc.what());
    }
}

void PowerDaemon::open_dashboard(bool settings) {
    if (!spawn_dashboard_) return;
    try {
        std::string exe = read_symlink("/proc/self/exe");
        if (exe.empty()) exe = "pc-power";
        std::vector<std::string> args = {exe, "dashboard"};
        if (settings) args.push_back("--settings");
        std::vector<gchar*> argv;
        argv.reserve(args.size() + 1);
        for (auto& arg : args) argv.push_back(arg.data());
        argv.push_back(nullptr);
        GError* error = nullptr;
        const GSpawnFlags flags = static_cast<GSpawnFlags>(G_SPAWN_STDOUT_TO_DEV_NULL |
                                                           G_SPAWN_STDERR_TO_DEV_NULL);
        const gboolean ok = g_spawn_async(nullptr, argv.data(), nullptr, flags, nullptr, nullptr,
                                          nullptr, &error);
        if (!ok) {
            log_warn(std::string("İstatistik paneli başlatılamadı: ") +
                     (error != nullptr ? error->message : "bilinmeyen hata"));
            if (error != nullptr) g_error_free(error);
        }
    } catch (const std::exception& exc) {
        log_error(std::string("İstatistik paneli başlatılamadı: ") + exc.what());
    }
}

void PowerDaemon::run() {
    prepare();
    install_signals();
    loop_ = g_main_loop_new(nullptr, FALSE);
    safe_tick();
    timeout_source_ = g_timeout_add(1000, on_timeout, this);
    g_main_loop_run(loop_);
    cleanup();
}

void PowerDaemon::cleanup() {
    if (cleaned_) return;
    cleaned_ = true;
    stopping_ = true;
    if (timeout_source_ != 0) {
        if (g_main_context_find_source_by_id(nullptr, timeout_source_) != nullptr) {
            g_source_remove(timeout_source_);
        }
        timeout_source_ = 0;
    }
    if (loop_ != nullptr) {
        if (g_main_loop_is_running(loop_)) g_main_loop_quit(loop_);
        g_main_loop_unref(loop_);
        loop_ = nullptr;
    }
    // Sinyal kaynakları süreç kapanırken GLib tarafından temizlenir; burada
    // g_source_remove çağırmak tetiklenmiş kaynaklar için uyarı üretir.
    signal_sources_.clear();
    indicator_.reset();
    if (sampler_) sampler_->close();
    sampler_.reset();
    storage_.reset();
    release_lock();
}

int run_daemon() {
    try {
        PowerDaemon daemon;
        log_info(str_printf("PC Güç İzleme arka plan servisi başladı (pid=%d)",
                            static_cast<int>(getpid())));
        daemon.run();
        log_info("PC Güç İzleme arka plan servisi durdu.");
        return 0;
    } catch (const AlreadyRunningError&) {
        log_info("PC Güç İzleme zaten çalışıyor; ikinci kopya başlatılmadı.");
        return 0;
    } catch (const std::exception& exc) {
        log_error(std::string("Arka plan servisi başlatılamadı: ") + exc.what());
        return 1;
    }
}

}  // namespace pcpower
