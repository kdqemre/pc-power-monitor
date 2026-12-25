#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <thread>
#include <vector>

#include "common.hpp"
#include "config.hpp"
#include "daemon.hpp"
#include "harness.hpp"
#include "metrics.hpp"
#include "test_util.hpp"

using namespace pcpower;
namespace fs = std::filesystem;

namespace {

Sample fake_sample(double ts, double total = 80.0) {
    Sample s;
    s.ts = ts;
    s.total_w = total;
    s.powers = Powers{40.0, 20.0, 5.0, 3.0, 12.0};
    s.components = {
        {"cpu", "İşlemci", 40.0, "measured", "Intel RAPL · paket", 0.0},
        {"gpu", "Ekran kartı", 20.0, "measured", "NVML · yük %10", 0.0},
        {"ram", "RAM", 5.0, "estimated", "2×DIMM · %20 kullanım", 0.0},
        {"disk", "NVMe diskler", 3.0, "estimated", "2 NVMe · 0,0 MB/s", 0.0},
        {"board", "Anakart + fan", 12.0, "estimated", "Anakart, VRM, fanlar", 0.0},
    };
    s.cpu_temp_c = 55.0;
    s.gpu_temp_c = 43.0;
    s.gpu_util_pct = 10.0;
    s.gpu_name = "Test GPU";
    s.cpu_source = "measured";
    s.gpu_source = "measured";
    s.cpu_util_pct = 20.0;
    s.mem_util_pct = 20.0;
    s.dimm_count = 2;
    s.dimm_source = "dmidecode";
    s.nvme_count = 2;
    return s;
}

class FakeSampler : public ISampler {
   public:
    std::vector<Config> configs;
    std::shared_ptr<bool> closed_flag = std::make_shared<bool>(false);
    double total = 80.0;

    Sample read(double now_epoch, double) override { return fake_sample(now_epoch, total); }
    void update_config(const Config& config) override { configs.push_back(config); }
    void close() override { *closed_flag = true; }
};

struct Fixture {
    pctest::TempDir tmp;
    pctest::EnvVar data_env{"PC_POWER_DATA_DIR", (tmp.path / "data").string()};
    pctest::EnvVar config_env{"PC_POWER_CONFIG_DIR", (tmp.path / "config").string()};
    pctest::EnvVar runtime_env{"PC_POWER_RUNTIME_DIR", (tmp.path / "run").string()};
    pctest::EnvVar rapl_env{"PC_POWER_RAPL_DIR", (tmp.path / "rapl").string()};
    fs::path config_path = tmp.path / "config" / "config.json";
    std::vector<double> now{static_cast<double>(
        local_midnight_epoch({2026, 12, 25}) + 1 * 3600 + 10)};
    std::vector<double> mono{500.0};
    FakeSampler* fake = nullptr;
    std::shared_ptr<bool> closed_flag = std::make_shared<bool>(false);

    Fixture() { save_config(Config{}, config_path); }

    void advance(double seconds) {
        now[0] += seconds;
        mono[0] += seconds;
    }

    std::unique_ptr<PowerDaemon> make_daemon(bool spawn_dashboard = false) {
        DaemonOptions options;
        options.config_path = config_path;
        options.use_indicator = false;
        options.spawn_dashboard = spawn_dashboard;
        options.now_fn = [this]() { return now[0]; };
        options.mono_fn = [this]() { return mono[0]; };
        auto sampler = std::make_unique<FakeSampler>();
        sampler->closed_flag = closed_flag;
        fake = sampler.get();
        options.sampler = std::move(sampler);
        return std::make_unique<PowerDaemon>(std::move(options));
    }

    std::optional<State> read_state() {
        const auto text = read_text_file(state_path());
        if (!text) return std::nullopt;
        return state_from_json(*text);
    }
};

}  // namespace

TEST(daemon_ticks_accumulate_state_totals_and_config_reload) {
    Fixture f;
    auto daemon = f.make_daemon();
    const State first = daemon->tick();
    CHECK_NEAR(first.totals.today.kwh, 0.0, 1e-12);
    f.advance(1.0);
    const State second = daemon->tick();
    const double expected_one = 80.0 / 3600.0 / 1000.0;
    CHECK_NEAR(second.totals.today.kwh, expected_one, 1e-12);
    CHECK_NEAR(second.totals.week.kwh, expected_one, 1e-12);
    CHECK_NEAR(second.totals.month.kwh, expected_one, 1e-12);
    CHECK_EQ(second.charts.hours.size(), size_t(24));
    CHECK_EQ(second.charts.days.size(), size_t(14));
    CHECK_NEAR(second.live.total_w, 80.0, 1e-12);
    CHECK_NEAR(second.live.measured_w, 60.0, 1e-12);
    CHECK_NEAR(second.live.estimated_w, 20.0, 1e-12);
    CHECK_EQ(second.live.components.size(), size_t(5));

    f.advance(1.0);
    const State third = daemon->tick();
    CHECK_NEAR(third.totals.today.kwh, 2.0 * expected_one, 1e-12);
    CHECK_NEAR(third.totals.today.avg_w, 80.0, 1e-6);
    CHECK_NEAR(third.totals.today.peak_w, 80.0, 1e-6);
    const auto saved = f.read_state();
    CHECK(saved.has_value());
    if (saved) {
        CHECK_NEAR(saved->generated_at, f.now[0], 1e-9);
        CHECK_NEAR(saved->totals.today.kwh, 2.0 * expected_one, 1e-12);
    }

    // Ayar dosyasını değiştir ve bir sonraki turda yeniden yüklenmesini doğrula.
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    Config cfg = load_config(f.config_path);
    cfg.tariff_try_per_kwh = 4.0;
    cfg.panel_show_watts = false;
    save_config(cfg, f.config_path);
    f.advance(1.0);
    const State fourth = daemon->tick();
    CHECK(!f.fake->configs.empty());
    if (!f.fake->configs.empty()) CHECK_NEAR(f.fake->configs.back().tariff_try_per_kwh, 4.0, 1e-12);
    CHECK(!fourth.system.panel_show_watts);
    const double expected_after = 3.0 * expected_one;
    CHECK_NEAR(fourth.totals.today.kwh, expected_after, 1e-12);
    CHECK(fourth.totals.today.cost.has_value());
    if (fourth.totals.today.cost) CHECK_NEAR(*fourth.totals.today.cost, expected_after * 4.0, 1e-12);

    daemon->cleanup();
    CHECK(*f.closed_flag);
}

TEST(daemon_long_gap_is_not_counted_as_energy) {
    Fixture f;
    auto daemon = f.make_daemon();
    daemon->tick();
    f.advance(1.0);
    const State s1 = daemon->tick();
    const double before = s1.totals.today.kwh;
    f.advance(30.0);
    const State s2 = daemon->tick();
    CHECK_NEAR(s2.totals.today.kwh, before, 1e-12);
    f.advance(1.0);
    const State s3 = daemon->tick();
    CHECK(s3.totals.today.kwh > before);
}

TEST(daemon_day_rollover_resets_today_keeps_month) {
    Fixture f;
    auto daemon = f.make_daemon();
    daemon->tick();
    f.advance(1.0);
    daemon->tick();
    const double target =
        static_cast<double>(local_midnight_epoch({2026, 12, 25}) + 23 * 3600 + 59 * 60 + 59);
    f.advance(target - f.now[0]);
    const State before_midnight = daemon->tick();
    CHECK(before_midnight.totals.today.kwh > 0.0);
    const double month_before = before_midnight.totals.month.kwh;
    f.advance(1.0);
    const State after_midnight = daemon->tick();
    const double expected_new = 80.0 / 3600.0 / 1000.0;
    CHECK_NEAR(after_midnight.totals.today.kwh, expected_new, 1e-12);
    CHECK_EQ(after_midnight.totals.today.label, std::string("26 Aralık 2026, Cumartesi"));
    CHECK_NEAR(after_midnight.totals.month.kwh, month_before + expected_new, 1e-12);
}

TEST(daemon_second_instance_rejected_and_cleanup_releases_lock) {
    Fixture f;
    auto first = f.make_daemon();
    bool rejected = false;
    try {
        DaemonOptions options;
        options.config_path = f.config_path;
        options.use_indicator = false;
        options.spawn_dashboard = false;
        options.now_fn = [&f]() { return f.now[0]; };
        options.mono_fn = [&f]() { return f.mono[0]; };
        options.sampler = std::make_unique<FakeSampler>();
        PowerDaemon second(std::move(options));
    } catch (const AlreadyRunningError&) {
        rejected = true;
    }
    CHECK(rejected);
    first->cleanup();
    CHECK(*f.closed_flag);
    first->cleanup();  // idempotent
    auto second = f.make_daemon();
    CHECK(second != nullptr);
    CHECK_NEAR(second->tick().generated_at, f.now[0], 1e-9);
    second->cleanup();
}

TEST(daemon_spawn_disabled_open_dashboard_is_noop) {
    Fixture f;
    auto daemon = f.make_daemon(false);
    daemon->open_dashboard(false);
    daemon->open_dashboard(true);
    CHECK_NEAR(daemon->tick().generated_at, f.now[0], 1e-9);
}

TEST(daemon_cleanup_idempotent_without_run) {
    Fixture f;
    auto daemon = f.make_daemon();
    daemon->cleanup();
    daemon->cleanup();
    CHECK_NEAR(f.mono[0], 500.0, 1e-12);
}
