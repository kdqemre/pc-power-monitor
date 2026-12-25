#include <cmath>
#include <filesystem>

#include "common.hpp"
#include "harness.hpp"
#include "storage.hpp"
#include "test_util.hpp"

using namespace pcpower;
namespace fs = std::filesystem;

namespace {

Powers make_powers(double cpu = 0, double gpu = 0, double ram = 0, double disk = 0,
                   double board = 0) {
    return Powers{cpu, gpu, ram, disk, board};
}

int64_t ts(int y, int m, int d, int hh, int mm, int ss) {
    return local_midnight_epoch({y, m, d}) + hh * 3600LL + mm * 60LL + ss;
}

}  // namespace

TEST(storage_single_sample_energy_peak_and_average) {
    pctest::TempDir tmp;
    PowerStorage storage(tmp.path / "power.db");
    storage.record_sample(ts(2026, 12, 25, 1, 0, 10), make_powers(10, 20, 3, 4, 5), 2.0);
    const PeriodBounds bounds = period_bounds(ts(2026, 12, 25, 1, 0, 12));
    const Aggregate agg = storage.aggregate(bounds.today.start, bounds.today.end);
    CHECK_NEAR(agg.total_wh, 42.0 * 2.0 / 3600.0, 1e-9);
    CHECK_NEAR(agg.kwh, 42.0 * 2.0 / 3600.0 / 1000.0, 1e-12);
    CHECK_NEAR(agg.component_kwh[0], 10.0 * 2.0 / 3600.0 / 1000.0, 1e-12);
    CHECK_NEAR(agg.component_kwh[4], 5.0 * 2.0 / 3600.0 / 1000.0, 1e-12);
    CHECK_NEAR(agg.avg_w, 42.0, 1e-6);
    CHECK_NEAR(agg.peak_w, 42.0, 1e-6);
    CHECK_NEAR(agg.duration_s, 2.0, 1e-6);
}

TEST(storage_minute_upsert_and_boundary) {
    pctest::TempDir tmp;
    PowerStorage storage(tmp.path / "power.db");
    storage.record_sample(ts(2026, 12, 25, 1, 0, 10), make_powers(10), 1.0);
    storage.record_sample(ts(2026, 12, 25, 1, 0, 50), make_powers(20), 1.0);
    storage.record_sample(ts(2026, 12, 25, 1, 1, 5), make_powers(30), 1.0);
    CHECK_EQ(storage.row_count(), 2);
    const PeriodBounds bounds = period_bounds(ts(2026, 12, 25, 1, 2, 0));
    const Aggregate agg = storage.aggregate(bounds.today.start, bounds.today.end);
    CHECK_NEAR(agg.total_wh, 60.0 / 3600.0, 1e-9);
    CHECK_NEAR(agg.avg_w, 20.0, 1e-6);
    CHECK_NEAR(agg.peak_w, 30.0, 1e-6);
    CHECK_NEAR(agg.duration_s, 3.0, 1e-6);
}

TEST(storage_invalid_dt_and_negative_values_ignored) {
    pctest::TempDir tmp;
    PowerStorage storage(tmp.path / "power.db");
    const auto moment = ts(2026, 12, 25, 1, 0, 10);
    storage.record_sample(moment, make_powers(100), 0.0);
    storage.record_sample(moment, make_powers(100), -1.0);
    CHECK_EQ(storage.row_count(), 0);
    storage.record_sample(moment, make_powers(-50, 10, -1, 0, 0), 1.0);
    const PeriodBounds bounds = period_bounds(ts(2026, 12, 25, 1, 1, 0));
    const Aggregate agg = storage.aggregate(bounds.today.start, bounds.today.end);
    CHECK_NEAR(agg.avg_w, 10.0, 1e-6);
    CHECK_NEAR(agg.peak_w, 10.0, 1e-6);
}

TEST(storage_today_week_month_boundaries) {
    pctest::TempDir tmp;
    PowerStorage storage(tmp.path / "power.db");
    const int64_t now = ts(2026, 12, 25, 1, 30, 0);
    const PeriodBounds bounds = period_bounds(now);
    const std::pair<int64_t, double> entries[] = {
        {ts(2026, 11, 30, 23, 59, 30), 5.0},
        {ts(2026, 12, 1, 0, 0, 30), 11.0},
        {ts(2026, 12, 20, 23, 59, 30), 13.0},
        {ts(2026, 12, 21, 0, 0, 10), 17.0},
        {ts(2026, 12, 25, 0, 0, 20), 19.0},
        {ts(2026, 12, 25, 1, 10, 0), 23.0},
        {ts(2026, 12, 26, 0, 0, 0), 29.0},
    };
    for (const auto& [moment, power] : entries) {
        storage.record_sample(moment, make_powers(power), 3600.0);
    }
    const Aggregate today = storage.aggregate(bounds.today.start, bounds.today.end);
    const Aggregate week = storage.aggregate(bounds.week.start, bounds.week.end);
    const Aggregate month = storage.aggregate(bounds.month.start, bounds.month.end);
    CHECK_NEAR(today.kwh, (19.0 + 23.0) / 1000.0, 1e-9);
    CHECK_NEAR(week.kwh, (17.0 + 19.0 + 23.0 + 29.0) / 1000.0, 1e-9);
    CHECK_NEAR(month.kwh, (11.0 + 13.0 + 17.0 + 19.0 + 23.0 + 29.0) / 1000.0, 1e-9);
    CHECK_NEAR(today.avg_w, 21.0, 1e-6);
    CHECK_NEAR(today.peak_w, 23.0, 1e-6);
    CHECK_NEAR(today.duration_s, 7200.0, 1e-6);
    const Aggregate today_end =
        storage.aggregate(bounds.today.start, bounds.today.end - 1);
    CHECK_NEAR(today_end.kwh, today.kwh, 1e-12);
}

TEST(storage_hourly_series_window_and_average) {
    pctest::TempDir tmp;
    PowerStorage storage(tmp.path / "power.db");
    const int64_t now = ts(2026, 12, 25, 1, 52, 30);
    storage.record_sample(ts(2026, 12, 24, 1, 59, 50), make_powers(500), 1.0);
    storage.record_sample(ts(2026, 12, 24, 2, 0, 10), make_powers(40), 1.0);
    storage.record_sample(ts(2026, 12, 24, 2, 0, 20), make_powers(40), 1.0);
    storage.record_sample(ts(2026, 12, 25, 0, 30, 0), make_powers(60), 1.0);
    storage.record_sample(ts(2026, 12, 25, 1, 5, 0), make_powers(30), 1.0);
    storage.record_sample(ts(2026, 12, 25, 1, 5, 1), make_powers(30), 1.0);
    const auto series = storage.hourly_series(now, 24);
    CHECK_EQ(series.size(), size_t(24));
    if (series.size() != 24) return;
    CHECK_EQ(series[0].label, std::string("02:00"));
    CHECK_EQ(series[23].label, std::string("01:00"));
    CHECK(series[23].is_current);
    CHECK(!series[0].is_current);
    CHECK_NEAR(series[0].avg_w, 40.0, 1e-6);
    CHECK_NEAR(series[23].avg_w, 30.0, 1e-6);
    CHECK_NEAR(series[23].kwh, 30.0 * 2.0 / 3600.0 / 1000.0, 1e-12);
    int zero_count = 0;
    for (const auto& b : series) {
        if (b.avg_w == 0.0) ++zero_count;
        if (b.label == "00:00") CHECK_NEAR(b.avg_w, 60.0, 1e-6);
    }
    CHECK_EQ(zero_count, 21);
}

TEST(storage_daily_series_window_and_grouping) {
    pctest::TempDir tmp;
    PowerStorage storage(tmp.path / "power.db");
    const int64_t now = ts(2026, 12, 25, 12, 0, 0);
    storage.record_sample(ts(2026, 12, 11, 23, 59, 50), make_powers(900), 1.0);
    storage.record_sample(ts(2026, 12, 12, 0, 0, 10), make_powers(10), 60.0);
    storage.record_sample(ts(2026, 12, 24, 15, 0, 0), make_powers(20), 60.0);
    storage.record_sample(ts(2026, 12, 25, 0, 0, 5), make_powers(30), 60.0);
    storage.record_sample(ts(2026, 12, 25, 11, 59, 0), make_powers(40), 60.0);
    const auto series = storage.daily_series(now, 14);
    CHECK_EQ(series.size(), size_t(14));
    if (series.size() != 14) return;
    CHECK_EQ(series[0].date, std::string("2026-12-12"));
    CHECK_EQ(series[0].weekday, std::string("Cmt"));
    CHECK_EQ(series[13].date, std::string("2026-12-25"));
    CHECK_EQ(series[13].weekday, std::string("Cum"));
    CHECK(series[13].is_today);
    CHECK(!series[0].is_today);
    CHECK_NEAR(series[0].kwh, 10.0 * 60.0 / 3600.0 / 1000.0, 1e-12);
    CHECK_NEAR(series[13].kwh, (30.0 + 40.0) * 60.0 / 3600.0 / 1000.0, 1e-12);
    CHECK_NEAR(series[13].avg_w, 35.0, 1e-6);
    double total = 0.0;
    for (const auto& b : series) total += b.kwh;
    CHECK_NEAR(total, (10.0 + 20.0 + 30.0 + 40.0) * 60.0 / 3600.0 / 1000.0, 1e-12);
}

TEST(storage_empty_database_returns_zeros) {
    pctest::TempDir tmp;
    PowerStorage storage(tmp.path / "power.db");
    const PeriodBounds bounds = period_bounds(ts(2026, 12, 25, 12, 0, 0));
    const Aggregate agg = storage.aggregate(bounds.today.start, bounds.today.end);
    CHECK_NEAR(agg.kwh, 0.0, 1e-12);
    CHECK_NEAR(agg.avg_w, 0.0, 1e-12);
    CHECK_NEAR(agg.peak_w, 0.0, 1e-12);
    CHECK_NEAR(agg.duration_s, 0.0, 1e-12);
    const auto hours = storage.hourly_series(ts(2026, 12, 25, 12, 0, 0), 24);
    const auto days = storage.daily_series(ts(2026, 12, 25, 12, 0, 0), 14);
    CHECK_EQ(hours.size(), size_t(24));
    CHECK_EQ(days.size(), size_t(14));
    for (const auto& h : hours) {
        CHECK_NEAR(h.avg_w, 0.0, 1e-12);
        CHECK_NEAR(h.kwh, 0.0, 1e-12);
    }
    for (const auto& d : days) {
        CHECK_NEAR(d.kwh, 0.0, 1e-12);
        CHECK_NEAR(d.avg_w, 0.0, 1e-12);
    }
}

TEST(storage_persistence_across_reopen) {
    pctest::TempDir tmp;
    const fs::path path = tmp.path / "power.db";
    const int64_t moment = ts(2026, 12, 25, 1, 0, 10);
    const PeriodBounds bounds = period_bounds(moment);
    Aggregate before;
    {
        PowerStorage first(path);
        first.record_sample(moment, make_powers(10, 20, 3, 4, 5), 1.0);
        before = first.aggregate(bounds.today.start, bounds.today.end);
    }
    PowerStorage second(path);
    const Aggregate after = second.aggregate(bounds.today.start, bounds.today.end);
    CHECK_NEAR(before.total_wh, after.total_wh, 1e-12);
    CHECK_EQ(second.row_count(), 1);
    second.record_sample(moment + 20, make_powers(10, 20, 3, 4, 5), 1.0);
    const Aggregate merged = second.aggregate(bounds.today.start, bounds.today.end);
    CHECK_NEAR(merged.total_wh, 2.0 * 42.0 / 3600.0, 1e-9);
    CHECK_EQ(second.row_count(), 1);
}

TEST(storage_prune_removes_old_rows_only) {
    pctest::TempDir tmp;
    PowerStorage storage(tmp.path / "power.db");
    const int64_t now = ts(2026, 12, 25, 12, 0, 0);
    storage.record_sample(ts(2025, 1, 1, 12, 0, 0), make_powers(100), 1.0);
    storage.record_sample(ts(2026, 11, 30, 12, 0, 0), make_powers(100), 1.0);
    storage.record_sample(ts(2026, 12, 25, 12, 0, 0), make_powers(100), 1.0);
    const int removed = storage.prune(now, 30);
    CHECK_EQ(removed, 1);
    CHECK_EQ(storage.row_count(), 2);
}
