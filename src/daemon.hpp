#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <glib.h>

#include "common.hpp"
#include "config.hpp"
#include "indicator.hpp"
#include "metrics.hpp"
#include "sensors.hpp"
#include "storage.hpp"

namespace pcpower {

class AlreadyRunningError : public std::runtime_error {
   public:
    using std::runtime_error::runtime_error;
};

struct DaemonOptions {
    std::optional<std::filesystem::path> config_path;
    bool use_indicator = true;
    bool spawn_dashboard = true;
    bool prune_on_start = true;
    std::function<double()> now_fn = wall_time;
    std::function<double()> mono_fn = monotonic_time;
    std::unique_ptr<ISampler> sampler;  // test enjeksiyonu; boşsa gerçek PowerSampler
};

class PowerDaemon {
   public:
    explicit PowerDaemon(DaemonOptions options = {});
    ~PowerDaemon();
    PowerDaemon(const PowerDaemon&) = delete;
    PowerDaemon& operator=(const PowerDaemon&) = delete;

    void prepare();
    State tick();
    void run();
    void cleanup();
    void request_quit();
    void open_dashboard(bool settings = false);

   private:
    void acquire_lock();
    void release_lock();
    void maybe_reload_config();
    void install_signals();
    void safe_tick();
    static gboolean on_timeout(gpointer data);
    static gboolean on_signal(gpointer data);

    DaemonOptions options_;
    std::function<double()> now_fn_;
    std::function<double()> mono_fn_;
    bool use_indicator_ = true;
    bool spawn_dashboard_ = true;

    Config config_;
    std::optional<double> config_mtime_;
    std::unique_ptr<ISampler> sampler_;
    std::unique_ptr<PowerStorage> storage_;
    std::unique_ptr<Indicator> indicator_;

    int lock_fd_ = -1;
    bool has_last_mono_ = false;
    double last_mono_ = 0.0;
    Charts charts_;
    int64_t charts_minute_ = -1;
    double charts_mono_ = 0.0;
    bool charts_valid_ = false;

    GMainLoop* loop_ = nullptr;
    guint timeout_source_ = 0;
    bool stopping_ = false;
    bool cleaned_ = false;
    std::vector<guint> signal_sources_;
};

int run_daemon();

}  // namespace pcpower
