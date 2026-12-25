#include <cmath>
#include <filesystem>

#include "common.hpp"
#include "harness.hpp"
#include "metrics.hpp"
#include "test_util.hpp"

using namespace pcpower;

namespace {

Sample make_sample(double total = 80.0, bool with_gpu = true) {
    Sample s;
    s.ts = 1000.0;
    s.total_w = total;
    s.powers = Powers{40.0, with_gpu ? 20.0 : 0.0, 5.0, 3.0, 12.0};
    s.components.push_back({"cpu", "İşlemci", 40.0, "estimated", "Tahmin · yük %12", 0.0});
    if (with_gpu) s.components.push_back({"gpu", "Ekran kartı", 20.0, "measured", "NVML · yük %9", 0.0});
    s.components.push_back({"ram", "RAM", 5.0, "estimated", "2×DIMM · %20 kullanım", 0.0});
    s.components.push_back({"disk", "NVMe diskler", 3.0, "estimated", "2 NVMe · 0,0 MB/s", 0.0});
    s.components.push_back({"board", "Anakart + fan", 12.0, "estimated", "Anakart, VRM, fanlar", 0.0});
    s.cpu_source = "estimated";
    s.gpu_source = with_gpu ? "measured" : "unavailable";
    s.cpu_temp_c = 55.0;
    if (with_gpu) {
        s.gpu_temp_c = 43.0;
        s.gpu_util_pct = 9.0;
        s.gpu_name = "NVIDIA GPU";
    }
    s.cpu_util_pct = 12.0;
    s.mem_util_pct = 20.0;
    s.dimm_count = 2;
    s.dimm_source = "auto";
    s.nvme_count = 2;
    return s;
}

}  // namespace

TEST(metrics_build_live_shares_and_measured_split) {
    const Live live = build_live(make_sample());
    CHECK_NEAR(live.total_w, 80.0, 1e-12);
    CHECK_NEAR(live.measured_w, 20.0, 1e-12);
    CHECK_NEAR(live.estimated_w, 60.0, 1e-12);
    CHECK_EQ(live.components.size(), size_t(5));
    double share_sum = 0.0;
    for (const auto& c : live.components) share_sum += c.share;
    CHECK_NEAR(share_sum, 1.0, 1e-12);
    if (live.components.size() == 5) {
        CHECK_NEAR(live.components[0].share, 0.5, 1e-12);
        CHECK_NEAR(live.components[1].share, 0.25, 1e-12);
    }
    CHECK(live.cpu_temp_c.has_value() && std::fabs(*live.cpu_temp_c - 55.0) < 1e-9);
    CHECK(live.gpu_temp_c.has_value() && std::fabs(*live.gpu_temp_c - 43.0) < 1e-9);
}

TEST(metrics_build_live_zero_total_and_missing_gpu) {
    const Live live = build_live(make_sample(0.0, false));
    for (const auto& c : live.components) CHECK_NEAR(c.share, 0.0, 1e-12);
    CHECK_NEAR(live.measured_w, 0.0, 1e-12);
    CHECK_NEAR(live.estimated_w, 60.0, 1e-12);
    CHECK(!live.gpu_temp_c.has_value());
    CHECK(!live.gpu_util_pct.has_value());
    CHECK(!live.gpu_name.has_value());
}

TEST(metrics_compute_totals_costs_and_tariff) {
    pctest::TempDir tmp;
    PowerStorage storage(tmp.path / "power.db");
    const int64_t now = local_midnight_epoch({2026, 12, 25}) + 1 * 3600 + 30 * 60;
    storage.record_sample(static_cast<double>(now), make_sample().powers, 3600.0);
    const PeriodTotals totals = compute_totals(storage, now, 2.5);
    for (const auto* period : {&totals.today, &totals.week, &totals.month}) {
        CHECK_NEAR(period->kwh, 0.08, 1e-9);
        CHECK(period->cost.has_value());
        if (period->cost) CHECK_NEAR(*period->cost, 0.2, 1e-9);
        CHECK_NEAR(period->avg_w, 80.0, 1e-6);
        CHECK_NEAR(period->peak_w, 80.0, 1e-6);
        CHECK_NEAR(period->tariff, 2.5, 1e-12);
    }
    CHECK_EQ(totals.today.label, std::string("25 Aralık 2026, Cuma"));
    CHECK_EQ(totals.week.label, std::string("21–27 Ara 2026"));
    CHECK_EQ(totals.month.label, std::string("Aralık 2026"));
    const PeriodTotals no_tariff = compute_totals(storage, now, 0.0);
    CHECK(!no_tariff.today.cost.has_value());
}

TEST(metrics_build_state_flags) {
    Config cfg;
    cfg.tariff_try_per_kwh = 3.0;
    cfg.panel_show_watts = false;
    const State state = build_state(make_sample(), cfg, PeriodTotals{}, Charts{}, 1234.5);
    CHECK_EQ(state.version, 1);
    CHECK_NEAR(state.generated_at, 1234.5, 1e-12);
    CHECK_NEAR(state.system.tariff, 3.0, 1e-12);
    CHECK(!state.system.panel_show_watts);
    CHECK(!state.system.cpu_measured);
    CHECK(state.system.gpu_measured);
    CHECK_EQ(state.system.dimm_source, std::string("auto"));
    CHECK_EQ(state.system.dimm_count, 2);
}

TEST(metrics_state_json_roundtrip_with_null_cost) {
    State state;
    state.generated_at = 1234.5;
    state.live = build_live(make_sample());
    state.totals.today = {"25 Aralık 2026, Cuma", 0.08, std::nullopt, 80.0, 80.0, 3600.0,
                          100, 200, 0.0};
    state.totals.week = {"21–27 Ara 2026", 0.08, 0.2, 80.0, 80.0, 3600.0, 50, 500, 2.5};
    state.totals.month = state.totals.week;
    state.charts.hours.push_back({"01:00", 1, 30.0, 0.002, true});
    state.charts.days.push_back({"2026-12-25", "25", "Cum", 25, 0.004, 80.0, true});
    Config cfg;
    cfg.tariff_try_per_kwh = 0.0;
    state.system.tariff = 0.0;
    state.system.cpu_measured = false;
    state.system.gpu_measured = true;
    state.system.cpu_source = "estimated";
    state.system.gpu_source = "measured";
    state.system.dimm_count = 2;
    state.system.dimm_source = "auto";
    state.system.nvme_count = 2;
    state.system.gpu_name = "NVIDIA GPU";

    const std::string json = state_to_json(state);
    CHECK(json.find("\"cost\":null") != std::string::npos);
    auto parsed = state_from_json(json);
    CHECK(parsed.has_value());
    if (!parsed) return;
    CHECK_EQ(parsed->version, 1);
    CHECK_NEAR(parsed->generated_at, 1234.5, 1e-12);
    CHECK_NEAR(parsed->live.total_w, 80.0, 1e-12);
    CHECK_EQ(parsed->live.components.size(), size_t(5));
    if (parsed->live.components.size() == 5) {
        CHECK_EQ(parsed->live.components[0].id, std::string("cpu"));
        CHECK_NEAR(parsed->live.components[0].share, 0.5, 1e-12);
        CHECK_EQ(parsed->live.components[0].detail, std::string("Tahmin · yük %12"));
    }
    CHECK(!parsed->totals.today.cost.has_value());
    CHECK(parsed->totals.week.cost.has_value());
    if (parsed->totals.week.cost) CHECK_NEAR(*parsed->totals.week.cost, 0.2, 1e-9);
    CHECK_EQ(parsed->totals.today.label, std::string("25 Aralık 2026, Cuma"));
    CHECK_EQ(parsed->charts.hours.size(), size_t(1));
    CHECK_EQ(parsed->charts.days.size(), size_t(1));
    if (!parsed->charts.hours.empty()) {
        CHECK_EQ(parsed->charts.hours[0].label, std::string("01:00"));
        CHECK(parsed->charts.hours[0].is_current);
    }
    if (!parsed->charts.days.empty()) {
        CHECK_EQ(parsed->charts.days[0].weekday, std::string("Cum"));
        CHECK(parsed->charts.days[0].is_today);
    }
    CHECK(!parsed->system.panel_show_watts == false);
    CHECK(parsed->system.gpu_measured);
    CHECK(parsed->system.gpu_name.has_value() && *parsed->system.gpu_name == "NVIDIA GPU");
    CHECK(!state_from_json("{bozuk").has_value());
    CHECK(!state_from_json("[1,2]").has_value());
}

TEST(metrics_state_json_null_optional_fields) {
    State state;
    Sample sample = make_sample(0.0, false);
    sample.cpu_temp_c.reset();
    state.live = build_live(sample);
    state.generated_at = 1.0;
    state.system.panel_show_watts = true;
    const std::string json = state_to_json(state);
    auto parsed = state_from_json(json);
    CHECK(parsed.has_value());
    if (!parsed) return;
    CHECK(!parsed->live.cpu_temp_c.has_value());
    CHECK(!parsed->live.gpu_temp_c.has_value());
    CHECK(!parsed->live.gpu_name.has_value());
    CHECK(!parsed->totals.today.cost.has_value());
    CHECK(parsed->system.panel_show_watts);
}
