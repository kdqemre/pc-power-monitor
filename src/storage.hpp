#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <sqlite3.h>

#include "sensors.hpp"

namespace pcpower {

constexpr size_t kComponentCount = 5;

struct Aggregate {
    double total_wh = 0.0;
    double kwh = 0.0;
    double avg_w = 0.0;
    double peak_w = 0.0;
    double duration_s = 0.0;
    std::array<double, kComponentCount> component_kwh{};
};

struct HourBucket {
    std::string label;
    int hour = 0;
    double avg_w = 0.0;
    double kwh = 0.0;
    bool is_current = false;
};

struct DayBucket {
    std::string date;
    std::string label;
    std::string weekday;
    int day = 0;
    double kwh = 0.0;
    double avg_w = 0.0;
    bool is_today = false;
};

class PowerStorage {
   public:
    explicit PowerStorage(const std::filesystem::path& path);
    ~PowerStorage();
    PowerStorage(const PowerStorage&) = delete;
    PowerStorage& operator=(const PowerStorage&) = delete;

    void record_sample(double ts, const Powers& powers, double dt_s);
    Aggregate aggregate(int64_t start_ts, int64_t end_ts);
    std::vector<HourBucket> hourly_series(int64_t now_ts, int hours = 24);
    std::vector<DayBucket> daily_series(int64_t now_ts, int days = 14);
    int prune(int64_t now_ts, int keep_days = 400);
    int row_count();

    const std::filesystem::path& path() const { return path_; }

   private:
    std::filesystem::path path_;
    sqlite3* db_ = nullptr;
    void exec(const char* sql);
};

}  // namespace pcpower
