#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace pcpower {

inline constexpr const char* kVersion = "2.0.0";
inline constexpr const char* kStateVersion = "1";

namespace fs = std::filesystem;

// ---------------------------------------------------------------- yollar
fs::path home_dir();
fs::path data_dir();       // PC_POWER_DATA_DIR veya $XDG_DATA_HOME/pc-power-monitor/data
fs::path config_dir();     // PC_POWER_CONFIG_DIR veya $XDG_CONFIG_HOME/pc-power-monitor
fs::path runtime_dir();    // PC_POWER_RUNTIME_DIR veya $XDG_RUNTIME_DIR/pc-power-monitor
fs::path rapl_dir();       // PC_POWER_RAPL_DIR veya /run/pc-power-monitor
fs::path db_path();
fs::path config_path();
fs::path state_path();
fs::path lock_path();
fs::path rapl_json_path();
fs::path hardware_json_path();
fs::path ensure_runtime_dir();
std::optional<std::string> env_string(const char* name);
fs::path env_path_or(const char* name, const fs::path& fallback);

// ---------------------------------------------------------------- dosya / süreç
std::optional<std::string> read_text_file(const fs::path& path);
void write_text_atomic(const fs::path& path, const std::string& data, mode_t mode = 0644);
std::optional<double> file_mtime(const fs::path& path);
bool file_exists(const fs::path& path);
double wall_time();
double monotonic_time();
std::string read_symlink(const fs::path& path);
void log_info(const std::string& message);
void log_warn(const std::string& message);
void log_error(const std::string& message);
std::string str_printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// ---------------------------------------------------------------- biçimlendirme
std::string format_number(double value, int decimals = 1, bool grouping = true);
std::string format_watts(double value, int decimals = 1);
std::string format_kwh(double value, int decimals = 3);
std::string format_try(double value, int decimals = 2);
std::optional<std::string> format_cost(double kwh, double tariff, int decimals = 2);
std::string format_temp(std::optional<double> value);
std::string format_mbps(double mbps);
std::string source_label(const std::string& source);

// ---------------------------------------------------------------- tarih / dönem
struct YMD {
    int y = 1970;
    int m = 1;
    int d = 1;
};

struct LocalDateTime {
    int year = 1970;
    int month = 1;
    int day = 1;
    int hour = 0;
    int minute = 0;
    int second = 0;
    int weekday_sun0 = 0;
};

struct PeriodBound {
    int64_t start = 0;
    int64_t end = 0;
    std::string label;
};

struct PeriodBounds {
    PeriodBound today;
    PeriodBound week;
    PeriodBound month;
};

LocalDateTime local_datetime(int64_t ts);
int64_t local_midnight_epoch(YMD date);
int64_t local_hour_epoch(int64_t ts);
YMD add_days(YMD date, int days);
int iso_weekday(YMD date);  // 1 = Pazartesi ... 7 = Pazar
PeriodBounds period_bounds(int64_t now_ts);
std::string local_hhmmss(double ts);
std::string iso_date(YMD date);

}  // namespace pcpower
