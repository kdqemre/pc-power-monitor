#include "storage.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>

#include "common.hpp"

namespace pcpower {

namespace {

const char* kSchema = R"SQL(
CREATE TABLE IF NOT EXISTS minute_buckets (
    ts INTEGER PRIMARY KEY,
    cpu_wh REAL NOT NULL DEFAULT 0,
    gpu_wh REAL NOT NULL DEFAULT 0,
    ram_wh REAL NOT NULL DEFAULT 0,
    disk_wh REAL NOT NULL DEFAULT 0,
    board_wh REAL NOT NULL DEFAULT 0,
    total_wh REAL NOT NULL DEFAULT 0,
    duration_s REAL NOT NULL DEFAULT 0,
    max_total_w REAL NOT NULL DEFAULT 0
);
)SQL";

constexpr const char* kShortDaysTr[] = {"Pzt", "Sal", "Çar", "Per", "Cum", "Cmt", "Paz"};

double clean_power(double value) {
    return std::isfinite(value) && value > 0.0 ? value : 0.0;
}

class Statement {
   public:
    Statement(sqlite3* db, const char* sql) : db_(db) {
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr) != SQLITE_OK) {
            throw std::runtime_error(std::string("SQLite prepare hatası: ") + sqlite3_errmsg(db_));
        }
    }
    ~Statement() {
        if (stmt_ != nullptr) sqlite3_finalize(stmt_);
    }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    sqlite3_stmt* get() { return stmt_; }

   private:
    sqlite3* db_ = nullptr;
    sqlite3_stmt* stmt_ = nullptr;
};

void step_done(sqlite3* db, sqlite3_stmt* stmt) {
    const int rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        throw std::runtime_error(std::string("SQLite step hatası: ") + sqlite3_errmsg(db));
    }
}

int64_t date_key(int year, int month, int day) {
    return static_cast<int64_t>(year) * 10000 + month * 100 + day;
}

}  // namespace

PowerStorage::PowerStorage(const std::filesystem::path& path) : path_(path) {
    std::error_code ec;
    if (!path_.parent_path().empty()) std::filesystem::create_directories(path_.parent_path(), ec);
    if (sqlite3_open(path_.string().c_str(), &db_) != SQLITE_OK) {
        const std::string message = db_ != nullptr ? sqlite3_errmsg(db_) : "bilinmeyen hata";
        if (db_ != nullptr) sqlite3_close(db_);
        db_ = nullptr;
        throw std::runtime_error("Veritabanı açılamadı: " + message);
    }
    sqlite3_busy_timeout(db_, 5000);
    exec("PRAGMA journal_mode=WAL");
    exec("PRAGMA synchronous=NORMAL");
    exec("PRAGMA busy_timeout=5000");
    exec(kSchema);
}

PowerStorage::~PowerStorage() {
    if (db_ != nullptr) sqlite3_close(db_);
    db_ = nullptr;
}

void PowerStorage::exec(const char* sql) {
    char* error = nullptr;
    if (sqlite3_exec(db_, sql, nullptr, nullptr, &error) != SQLITE_OK) {
        const std::string message = error != nullptr ? error : "bilinmeyen hata";
        if (error != nullptr) sqlite3_free(error);
        throw std::runtime_error("SQLite hatası: " + message);
    }
}

void PowerStorage::record_sample(double ts, const Powers& powers, double dt_s) {
    if (!std::isfinite(dt_s) || dt_s <= 0.0 || !std::isfinite(ts)) return;
    const double values[kComponentCount] = {
        clean_power(powers.cpu), clean_power(powers.gpu), clean_power(powers.ram),
        clean_power(powers.disk), clean_power(powers.board)};
    double wh[kComponentCount];
    double total_wh = 0.0;
    double peak_w = 0.0;
    for (size_t i = 0; i < kComponentCount; ++i) {
        wh[i] = values[i] * dt_s / 3600.0;
        total_wh += wh[i];
        peak_w += values[i];
    }
    const int64_t minute_ts = static_cast<int64_t>(std::floor(ts / 60.0)) * 60;
    Statement statement(db_, R"SQL(
        INSERT INTO minute_buckets
            (ts, cpu_wh, gpu_wh, ram_wh, disk_wh, board_wh, total_wh, duration_s, max_total_w)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT(ts) DO UPDATE SET
            cpu_wh = cpu_wh + excluded.cpu_wh,
            gpu_wh = gpu_wh + excluded.gpu_wh,
            ram_wh = ram_wh + excluded.ram_wh,
            disk_wh = disk_wh + excluded.disk_wh,
            board_wh = board_wh + excluded.board_wh,
            total_wh = total_wh + excluded.total_wh,
            duration_s = duration_s + excluded.duration_s,
            max_total_w = MAX(max_total_w, excluded.max_total_w)
    )SQL");
    sqlite3_stmt* stmt = statement.get();
    sqlite3_bind_int64(stmt, 1, minute_ts);
    for (size_t i = 0; i < kComponentCount; ++i) sqlite3_bind_double(stmt, static_cast<int>(i + 2), wh[i]);
    sqlite3_bind_double(stmt, 7, total_wh);
    sqlite3_bind_double(stmt, 8, dt_s);
    sqlite3_bind_double(stmt, 9, peak_w);
    step_done(db_, stmt);
}

Aggregate PowerStorage::aggregate(int64_t start_ts, int64_t end_ts) {
    Statement statement(db_, R"SQL(
        SELECT COALESCE(SUM(cpu_wh), 0), COALESCE(SUM(gpu_wh), 0),
               COALESCE(SUM(ram_wh), 0), COALESCE(SUM(disk_wh), 0),
               COALESCE(SUM(board_wh), 0), COALESCE(SUM(total_wh), 0),
               COALESCE(SUM(duration_s), 0), COALESCE(MAX(max_total_w), 0)
        FROM minute_buckets
        WHERE ts >= ? AND ts < ?
    )SQL");
    sqlite3_stmt* stmt = statement.get();
    sqlite3_bind_int64(stmt, 1, start_ts);
    sqlite3_bind_int64(stmt, 2, end_ts);
    Aggregate result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        for (size_t i = 0; i < kComponentCount; ++i) {
            result.component_kwh[i] = sqlite3_column_double(stmt, static_cast<int>(i)) / 1000.0;
        }
        result.total_wh = sqlite3_column_double(stmt, 5);
        result.kwh = result.total_wh / 1000.0;
        result.duration_s = sqlite3_column_double(stmt, 6);
        result.peak_w = sqlite3_column_double(stmt, 7);
        result.avg_w = result.duration_s > 0.0 ? result.total_wh / (result.duration_s / 3600.0) : 0.0;
    }
    return result;
}

std::vector<HourBucket> PowerStorage::hourly_series(int64_t now_ts, int hours) {
    if (hours <= 0) return {};
    const int64_t current_hour_epoch = local_hour_epoch(now_ts);
    struct Working {
        HourBucket bucket;
        double wh = 0.0;
        double duration_s = 0.0;
    };
    std::vector<Working> work;
    work.reserve(static_cast<size_t>(hours));
    std::map<int64_t, size_t> index;
    for (int offset = hours - 1; offset >= 0; --offset) {
        const int64_t moment = current_hour_epoch - static_cast<int64_t>(offset) * 3600;
        const LocalDateTime dt = local_datetime(moment);
        const int64_t key = (((static_cast<int64_t>(dt.year) * 100 + dt.month) * 100 + dt.day) * 100 +
                             dt.hour);
        HourBucket bucket;
        bucket.label = str_printf("%02d:00", dt.hour);
        bucket.hour = dt.hour;
        bucket.is_current = offset == 0;
        index[key] = work.size();
        work.push_back({bucket, 0.0, 0.0});
    }
    const int64_t start_ts = current_hour_epoch - static_cast<int64_t>(hours - 1) * 3600 - 3600;
    const int64_t end_ts = now_ts + 60;
    Statement statement(db_,
                        "SELECT ts, total_wh, duration_s FROM minute_buckets WHERE ts >= ? AND ts <= ?");
    sqlite3_stmt* stmt = statement.get();
    sqlite3_bind_int64(stmt, 1, start_ts);
    sqlite3_bind_int64(stmt, 2, end_ts);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const int64_t ts = sqlite3_column_int64(stmt, 0);
        const double wh = sqlite3_column_double(stmt, 1);
        const double duration = sqlite3_column_double(stmt, 2);
        const LocalDateTime dt = local_datetime(ts);
        const int64_t key = (((static_cast<int64_t>(dt.year) * 100 + dt.month) * 100 + dt.day) * 100 +
                             dt.hour);
        const auto it = index.find(key);
        if (it == index.end()) continue;
        work[it->second].wh += wh;
        work[it->second].duration_s += duration;
    }
    std::vector<HourBucket> result;
    result.reserve(work.size());
    for (const auto& item : work) {
        HourBucket bucket = item.bucket;
        bucket.kwh = item.wh / 1000.0;
        bucket.avg_w = item.duration_s > 0.0 ? item.wh / (item.duration_s / 3600.0) : 0.0;
        result.push_back(bucket);
    }
    return result;
}

std::vector<DayBucket> PowerStorage::daily_series(int64_t now_ts, int days) {
    if (days <= 0) return {};
    const LocalDateTime now = local_datetime(now_ts);
    const YMD today{now.year, now.month, now.day};
    struct Working {
        DayBucket bucket;
        double wh = 0.0;
        double duration_s = 0.0;
    };
    std::vector<Working> work;
    work.reserve(static_cast<size_t>(days));
    std::map<int64_t, size_t> index;
    YMD first{};
    for (int offset = days - 1; offset >= 0; --offset) {
        const YMD date = add_days(today, -offset);
        if (offset == days - 1) first = date;
        DayBucket bucket;
        bucket.date = iso_date(date);
        bucket.day = date.d;
        bucket.label = std::to_string(date.d);
        bucket.weekday = kShortDaysTr[iso_weekday(date) - 1];
        bucket.is_today = offset == 0;
        index[date_key(date.y, date.m, date.d)] = work.size();
        work.push_back({bucket, 0.0, 0.0});
    }
    const int64_t start_ts = local_midnight_epoch(first);
    const int64_t end_ts = now_ts + 60;
    Statement statement(db_,
                        "SELECT ts, total_wh, duration_s FROM minute_buckets WHERE ts >= ? AND ts <= ?");
    sqlite3_stmt* stmt = statement.get();
    sqlite3_bind_int64(stmt, 1, start_ts);
    sqlite3_bind_int64(stmt, 2, end_ts);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const int64_t ts = sqlite3_column_int64(stmt, 0);
        const double wh = sqlite3_column_double(stmt, 1);
        const double duration = sqlite3_column_double(stmt, 2);
        const LocalDateTime dt = local_datetime(ts);
        const auto it = index.find(date_key(dt.year, dt.month, dt.day));
        if (it == index.end()) continue;
        work[it->second].wh += wh;
        work[it->second].duration_s += duration;
    }
    std::vector<DayBucket> result;
    result.reserve(work.size());
    for (const auto& item : work) {
        DayBucket bucket = item.bucket;
        bucket.kwh = item.wh / 1000.0;
        bucket.avg_w = item.duration_s > 0.0 ? item.wh / (item.duration_s / 3600.0) : 0.0;
        result.push_back(bucket);
    }
    return result;
}

int PowerStorage::prune(int64_t now_ts, int keep_days) {
    const LocalDateTime now = local_datetime(now_ts);
    const YMD today{now.year, now.month, now.day};
    const YMD cutoff_day = add_days(today, -keep_days);
    const int64_t cutoff = local_midnight_epoch(cutoff_day);
    Statement statement(db_, "DELETE FROM minute_buckets WHERE ts < ?");
    sqlite3_stmt* stmt = statement.get();
    sqlite3_bind_int64(stmt, 1, cutoff);
    step_done(db_, stmt);
    return sqlite3_changes(db_);
}

int PowerStorage::row_count() {
    Statement statement(db_, "SELECT COUNT(*) FROM minute_buckets");
    if (sqlite3_step(statement.get()) == SQLITE_ROW) return sqlite3_column_int(statement.get(), 0);
    return 0;
}

}  // namespace pcpower
