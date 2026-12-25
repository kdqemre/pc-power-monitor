#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "config.hpp"
#include "sensors.hpp"
#include "storage.hpp"

namespace pcpower {

struct Live {
    double total_w = 0.0;
    double measured_w = 0.0;
    double estimated_w = 0.0;
    std::vector<Component> components;
    std::optional<double> cpu_temp_c;
    std::optional<double> gpu_temp_c;
    std::optional<double> gpu_util_pct;
    std::optional<std::string> gpu_name;
    std::string cpu_source = "estimated";
    std::string gpu_source = "unavailable";
    double cpu_util_pct = 0.0;
    double mem_util_pct = 0.0;
    double timestamp = 0.0;
};

struct PeriodTotal {
    std::string label;
    double kwh = 0.0;
    std::optional<double> cost;
    double avg_w = 0.0;
    double peak_w = 0.0;
    double duration_s = 0.0;
    int64_t start = 0;
    int64_t end = 0;
    double tariff = 0.0;
};

struct PeriodTotals {
    PeriodTotal today;
    PeriodTotal week;
    PeriodTotal month;
};

struct Charts {
    std::vector<HourBucket> hours;
    std::vector<DayBucket> days;
};

struct SystemInfo {
    double tariff = 0.0;
    std::string currency = "TRY";
    bool panel_show_watts = true;
    bool cpu_measured = false;
    bool gpu_measured = false;
    std::string cpu_source;
    std::string gpu_source;
    int dimm_count = 0;
    std::string dimm_source;
    int nvme_count = 0;
    std::optional<std::string> gpu_name;
};

struct State {
    int version = 1;
    double generated_at = 0.0;
    Live live;
    PeriodTotals totals;
    Charts charts;
    SystemInfo system;
};

Live build_live(const Sample& sample);
PeriodTotals compute_totals(PowerStorage& storage, int64_t now_ts, double tariff);
State build_state(const Sample& sample, const Config& config, const PeriodTotals& totals,
                  const Charts& charts, double now_ts);
std::string state_to_json(const State& state);
std::optional<State> state_from_json(const std::string& text, std::string* error = nullptr);

}  // namespace pcpower
