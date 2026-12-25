#include "common.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace pcpower {

namespace {

const char* kDaysTr[] = {"Pazartesi", "Salı", "Çarşamba", "Perşembe", "Cuma", "Cumartesi", "Pazar"};
const char* kShortDaysTr[] = {"Pzt", "Sal", "Çar", "Per", "Cum", "Cmt", "Paz"};
const char* kMonthsTr[] = {"Ocak", "Şubat", "Mart", "Nisan", "Mayıs", "Haziran",
                           "Temmuz", "Ağustos", "Eylül", "Ekim", "Kasım", "Aralık"};
const char* kShortMonthsTr[] = {"Oca", "Şub", "Mar", "Nis", "May", "Haz",
                                "Tem", "Ağu", "Eyl", "Eki", "Kas", "Ara"};

std::chrono::sys_days to_sys_days(YMD date) {
    return std::chrono::sys_days{std::chrono::year{date.y} /
                                 std::chrono::month{static_cast<unsigned>(date.m)} /
                                 std::chrono::day{static_cast<unsigned>(date.d)}};
}

YMD from_sys_days(std::chrono::sys_days days) {
    const std::chrono::year_month_day ymd{days};
    return {static_cast<int>(ymd.year()), static_cast<int>(static_cast<unsigned>(ymd.month())),
            static_cast<int>(static_cast<unsigned>(ymd.day()))};
}

std::string day_label(YMD date) {
    const int idx = iso_weekday(date) - 1;
    return str_printf("%d %s %d, %s", date.d, kMonthsTr[date.m - 1], date.y, kDaysTr[idx]);
}

std::string month_label(YMD date) {
    return str_printf("%s %d", kMonthsTr[date.m - 1], date.y);
}

std::string week_label(YMD start) {
    const YMD end = add_days(start, 6);
    if (start.m == end.m && start.y == end.y) {
        return str_printf("%d–%d %s %d", start.d, end.d, kShortMonthsTr[end.m - 1], end.y);
    }
    if (start.y == end.y) {
        return str_printf("%d %s – %d %s %d", start.d, kShortMonthsTr[start.m - 1], end.d,
                          kShortMonthsTr[end.m - 1], end.y);
    }
    return str_printf("%d %s – %d %s %d", start.d, kShortMonthsTr[start.m - 1], end.d,
                      kShortMonthsTr[end.m - 1], end.y);
}

std::string timestamp_prefix() {
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        now.time_since_epoch()) %
                    1000;
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    localtime_r(&tt, &tm);
    return str_printf("%04d-%02d-%02d %02d:%02d:%02d,%03d", tm.tm_year + 1900, tm.tm_mon + 1,
                      tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec,
                      static_cast<int>(ms.count()));
}

void log_line(const char* level, const std::string& message) {
    std::fprintf(stderr, "%s [%s] %s\n", timestamp_prefix().c_str(), level, message.c_str());
    std::fflush(stderr);
}

}  // namespace

std::optional<std::string> env_string(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] == '\0') return std::nullopt;
    return std::string(value);
}

fs::path env_path_or(const char* name, const fs::path& fallback) {
    const auto value = env_string(name);
    return value ? fs::path(*value) : fallback;
}

fs::path home_dir() {
    if (const auto value = env_string("HOME")) return fs::path(*value);
    return fs::path("/tmp");
}

fs::path data_dir() {
    if (const auto value = env_string("PC_POWER_DATA_DIR")) return fs::path(*value);
    const fs::path base = env_string("XDG_DATA_HOME")
                              ? fs::path(*env_string("XDG_DATA_HOME"))
                              : home_dir() / ".local" / "share";
    return base / "pc-power-monitor" / "data";
}

fs::path config_dir() {
    if (const auto value = env_string("PC_POWER_CONFIG_DIR")) return fs::path(*value);
    const fs::path base = env_string("XDG_CONFIG_HOME")
                              ? fs::path(*env_string("XDG_CONFIG_HOME"))
                              : home_dir() / ".config";
    return base / "pc-power-monitor";
}

fs::path runtime_dir() {
    if (const auto value = env_string("PC_POWER_RUNTIME_DIR")) return fs::path(*value);
    const fs::path base = env_string("XDG_RUNTIME_DIR")
                              ? fs::path(*env_string("XDG_RUNTIME_DIR"))
                              : fs::path(str_printf("/tmp/pc-power-monitor-%d", static_cast<int>(getuid())));
    return base / "pc-power-monitor";
}

fs::path rapl_dir() {
    return env_path_or("PC_POWER_RAPL_DIR", fs::path("/run/pc-power-monitor"));
}

fs::path db_path() { return data_dir() / "power.db"; }
fs::path config_path() { return config_dir() / "config.json"; }
fs::path state_path() { return runtime_dir() / "state.json"; }
fs::path lock_path() { return runtime_dir() / "daemon.lock"; }
fs::path rapl_json_path() { return rapl_dir() / "rapl.json"; }
fs::path hardware_json_path() { return rapl_dir() / "hardware.json"; }

fs::path ensure_runtime_dir() {
    const fs::path path = runtime_dir();
    std::error_code ec;
    fs::create_directories(path, ec);
    return path;
}

std::optional<std::string> read_text_file(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (!input.good() && !input.eof()) return std::nullopt;
    return buffer.str();
}

void write_text_atomic(const fs::path& path, const std::string& data, mode_t mode) {
    const fs::path parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        fs::create_directories(parent, ec);
    }
    static unsigned long counter = 0;
    const fs::path tmp = parent / str_printf(".%s.tmp.%d.%lu", path.filename().c_str(),
                                             static_cast<int>(getpid()), ++counter);
    const std::string tmp_str = tmp.string();
    const int fd = ::open(tmp_str.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) {
        throw std::runtime_error(str_printf("Dosya yazılamadı (%s): %s", tmp_str.c_str(),
                                            std::strerror(errno)));
    }
    bool ok = true;
    size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t written = ::write(fd, data.data() + offset, data.size() - offset);
        if (written < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        offset += static_cast<size_t>(written);
    }
    if (ok && ::fchmod(fd, mode) != 0) ok = false;
    if (::close(fd) != 0) ok = false;
    if (!ok) {
        const int saved = errno;
        ::unlink(tmp_str.c_str());
        throw std::runtime_error(str_printf("Dosya yazılamadı (%s): %s", path.string().c_str(),
                                            std::strerror(saved)));
    }
    if (::rename(tmp_str.c_str(), path.string().c_str()) != 0) {
        const int saved = errno;
        ::unlink(tmp_str.c_str());
        throw std::runtime_error(str_printf("Dosya taşınamadı (%s): %s", path.string().c_str(),
                                            std::strerror(saved)));
    }
}

std::optional<double> file_mtime(const fs::path& path) {
    struct stat st {};
    if (::stat(path.string().c_str(), &st) != 0) return std::nullopt;
    return static_cast<double>(st.st_mtim.tv_sec) +
           static_cast<double>(st.st_mtim.tv_nsec) / 1e9;
}

bool file_exists(const fs::path& path) {
    struct stat st {};
    return ::stat(path.string().c_str(), &st) == 0;
}

double wall_time() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

double monotonic_time() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string read_symlink(const fs::path& path) {
    std::error_code ec;
    const fs::path target = fs::read_symlink(path, ec);
    return ec ? std::string() : target.string();
}

void log_info(const std::string& message) { log_line("INFO", message); }
void log_warn(const std::string& message) { log_line("WARN", message); }
void log_error(const std::string& message) { log_line("ERROR", message); }

std::string str_printf(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    const int needed = std::vsnprintf(nullptr, 0, fmt, copy);
    va_end(copy);
    if (needed <= 0) {
        va_end(args);
        return {};
    }
    std::string output(static_cast<size_t>(needed), '\0');
    std::vsnprintf(output.data(), output.size() + 1, fmt, args);
    va_end(args);
    return output;
}

std::string format_number(double value, int decimals, bool grouping) {
    if (decimals < 0) decimals = 0;
    if (decimals > 9) decimals = 9;
    if (!std::isfinite(value)) value = 0.0;
    bool negative = value < 0.0;
    long double scale = 1.0L;
    long long scale_int = 1;
    for (int i = 0; i < decimals; ++i) {
        scale *= 10.0L;
        scale_int *= 10;
    }
    long double scaled = std::fabs(static_cast<long double>(value)) * scale;
    const long double epsilon = 1e-9L * std::max(1.0L, scaled);
    const long long rounded = static_cast<long long>(std::floor(scaled + 0.5L + epsilon));
    if (rounded == 0) negative = false;
    const long long integer_part = rounded / scale_int;
    const long long fraction_part = rounded % scale_int;
    std::string integer_digits = std::to_string(integer_part);
    std::string grouped;
    if (grouping) {
        const size_t length = integer_digits.size();
        for (size_t i = 0; i < length; ++i) {
            if (i > 0 && (length - i) % 3 == 0) grouped.push_back('.');
            grouped.push_back(integer_digits[i]);
        }
    } else {
        grouped = integer_digits;
    }
    std::string result;
    if (negative) result.push_back('-');
    result += grouped;
    if (decimals > 0) {
        std::string fraction = std::to_string(fraction_part);
        if (static_cast<int>(fraction.size()) < decimals) {
            fraction = std::string(static_cast<size_t>(decimals - static_cast<int>(fraction.size())), '0') + fraction;
        }
        result.push_back(',');
        result += fraction;
    }
    return result;
}

std::string format_watts(double value, int decimals) {
    return format_number(value, decimals) + " W";
}

std::string format_kwh(double value, int decimals) {
    return format_number(value, decimals) + " kWh";
}

std::string format_try(double value, int decimals) {
    return "₺" + format_number(value, decimals);
}

std::optional<std::string> format_cost(double kwh, double tariff, int decimals) {
    if (!(tariff > 0.0)) return std::nullopt;
    return "≈ " + format_try(kwh * tariff, decimals);
}

std::string format_temp(std::optional<double> value) {
    if (!value.has_value()) return "—";
    return format_number(*value, 0) + "°C";
}

std::string format_mbps(double mbps) {
    if (mbps >= 1000.0) return format_number(mbps / 1000.0, 1) + " GB/s";
    return format_number(mbps, 1) + " MB/s";
}

std::string source_label(const std::string& source) {
    if (source == "measured") return "ölçüm";
    if (source == "estimated") return "tahmin";
    return "yok";
}

LocalDateTime local_datetime(int64_t ts) {
    const std::time_t time = static_cast<std::time_t>(ts);
    std::tm tm{};
    localtime_r(&time, &tm);
    return {tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
            tm.tm_min,           tm.tm_sec, tm.tm_wday};
}

int64_t local_midnight_epoch(YMD date) {
    std::tm tm{};
    tm.tm_year = date.y - 1900;
    tm.tm_mon = date.m - 1;
    tm.tm_mday = date.d;
    tm.tm_hour = 0;
    tm.tm_min = 0;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return static_cast<int64_t>(std::mktime(&tm));
}

int64_t local_hour_epoch(int64_t ts) {
    LocalDateTime lt = local_datetime(ts);
    std::tm tm{};
    tm.tm_year = lt.year - 1900;
    tm.tm_mon = lt.month - 1;
    tm.tm_mday = lt.day;
    tm.tm_hour = lt.hour;
    tm.tm_min = 0;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return static_cast<int64_t>(std::mktime(&tm));
}

YMD add_days(YMD date, int days) {
    return from_sys_days(to_sys_days(date) + std::chrono::days{days});
}

int iso_weekday(YMD date) {
    const std::chrono::weekday wd{to_sys_days(date)};
    return static_cast<int>(wd.iso_encoding());
}

PeriodBounds period_bounds(int64_t now_ts) {
    const LocalDateTime now = local_datetime(now_ts);
    const YMD today{now.year, now.month, now.day};
    const int weekday = iso_weekday(today);
    const YMD week_start = add_days(today, -(weekday - 1));
    const YMD week_end = add_days(week_start, 7);
    const YMD month_start{today.y, today.m, 1};
    int next_y = today.y;
    int next_m = today.m + 1;
    if (next_m > 12) {
        next_m = 1;
        ++next_y;
    }
    const YMD next_month{next_y, next_m, 1};
    const YMD tomorrow = add_days(today, 1);
    PeriodBounds bounds;
    bounds.today = {local_midnight_epoch(today), local_midnight_epoch(tomorrow), day_label(today)};
    bounds.week = {local_midnight_epoch(week_start), local_midnight_epoch(week_end),
                   week_label(week_start)};
    bounds.month = {local_midnight_epoch(month_start), local_midnight_epoch(next_month),
                    month_label(month_start)};
    return bounds;
}

std::string local_hhmmss(double ts) {
    const LocalDateTime lt = local_datetime(static_cast<int64_t>(ts));
    return str_printf("%02d:%02d:%02d", lt.hour, lt.minute, lt.second);
}

std::string iso_date(YMD date) {
    return str_printf("%04d-%02d-%02d", date.y, date.m, date.d);
}

}  // namespace pcpower
