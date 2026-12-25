#include <chrono>
#include <cmath>
#include <thread>

#include "common.hpp"
#include "config.hpp"
#include "harness.hpp"
#include "json_util.hpp"
#include "test_util.hpp"

using namespace pcpower;

TEST(format_turkish_numbers) {
    CHECK_EQ(format_number(1234.567, 2), "1.234,57");
    CHECK_EQ(format_number(0.421, 3), "0,421");
    CHECK_EQ(format_number(-0.0001, 2), "0,00");
    CHECK_EQ(format_number(999.5, 0), "1.000");
    CHECK_EQ(format_number(12.5, 1, false), "12,5");
    CHECK_EQ(format_number(61.05, 1), "61,1");
    CHECK_EQ(format_number(36.25, 1), "36,3");
    CHECK_EQ(format_watts(131.59), "131,6 W");
    CHECK_EQ(format_kwh(0.4214), "0,421 kWh");
    CHECK_EQ(format_try(1.0525), "₺1,05");
    CHECK_EQ(format_number(0.0, 3), "0,000");
    CHECK_EQ(format_number(-1234.5, 1), "-1.234,5");
}

TEST(cost_only_with_positive_tariff) {
    CHECK(!format_cost(10.0, 0.0).has_value());
    CHECK(!format_cost(10.0, -1.0).has_value());
    CHECK_EQ(*format_cost(10.0, 2.5), "≈ ₺25,00");
    CHECK_EQ(*format_cost(0.421, 2.5), "≈ ₺1,05");
}

TEST(temp_and_mbps_formatting) {
    CHECK_EQ(format_temp(std::nullopt), "—");
    CHECK_EQ(format_temp(56.0), "56°C");
    CHECK_EQ(format_mbps(0.0), "0,0 MB/s");
    CHECK_EQ(format_mbps(127.4), "127,4 MB/s");
    CHECK_EQ(format_mbps(1500.0), "1,5 GB/s");
    CHECK_EQ(source_label("measured"), "ölçüm");
    CHECK_EQ(source_label("estimated"), "tahmin");
    CHECK_EQ(source_label("unavailable"), "yok");
}

TEST(period_bounds_friday_inside_month) {
    const int64_t now = local_midnight_epoch({2026, 12, 25}) + 1 * 3600 + 52 * 60 + 30;
    const PeriodBounds bounds = period_bounds(now);
    CHECK_EQ(bounds.today.start, local_midnight_epoch({2026, 12, 25}));
    CHECK_EQ(bounds.today.end, local_midnight_epoch({2026, 12, 26}));
    CHECK_EQ(bounds.today.label, "25 Aralık 2026, Cuma");
    CHECK_EQ(bounds.week.start, local_midnight_epoch({2026, 12, 21}));
    CHECK_EQ(bounds.week.end, local_midnight_epoch({2026, 12, 28}));
    CHECK_EQ(bounds.week.label, "21–27 Ara 2026");
    CHECK_EQ(bounds.month.start, local_midnight_epoch({2026, 12, 1}));
    CHECK_EQ(bounds.month.end, local_midnight_epoch({2027, 1, 1}));
    CHECK_EQ(bounds.month.label, "Aralık 2026");
}

TEST(period_bounds_week_spanning_year_and_month) {
    const int64_t now = local_midnight_epoch({2026, 12, 31}) + 23 * 3600;
    const PeriodBounds bounds = period_bounds(now);
    CHECK_EQ(bounds.week.label, "28 Ara – 3 Oca 2027");
    CHECK_EQ(bounds.today.label, "31 Aralık 2026, Perşembe");
    CHECK_EQ(bounds.month.end, local_midnight_epoch({2027, 1, 1}));
}

TEST(period_bounds_week_spanning_two_months) {
    const int64_t now = local_midnight_epoch({2026, 9, 30}) + 12 * 3600;
    const PeriodBounds bounds = period_bounds(now);
    CHECK_EQ(bounds.week.label, "28 Eyl – 4 Eki 2026");
    CHECK_EQ(bounds.today.label, "30 Eylül 2026, Çarşamba");
}

TEST(period_bounds_leap_year_february) {
    const int64_t now = local_midnight_epoch({2028, 2, 15}) + 12 * 3600;
    const PeriodBounds bounds = period_bounds(now);
    CHECK_EQ(bounds.month.start, local_midnight_epoch({2028, 2, 1}));
    CHECK_EQ(bounds.month.end, local_midnight_epoch({2028, 3, 1}));
    CHECK_EQ(bounds.month.label, "Şubat 2028");
    CHECK_EQ(local_hhmmss(local_midnight_epoch({2026, 12, 25}) + 3661 + 2), "01:01:03");
}

TEST(json_helpers_parse_types_and_missing) {
    auto doc = JsonDoc::parse(R"({"d": 1.5, "i": 7, "b": true, "s": "x", "n": null, "o": {"k": 1}, "a": [1,2]})");
    CHECK(doc.has_value());
    JsonObject* root = doc ? doc->root_object() : nullptr;
    CHECK(root != nullptr);
    CHECK_NEAR(json_double(root, "d", 0), 1.5, 1e-12);
    CHECK_NEAR(json_double(root, "i", 0), 7.0, 1e-12);
    CHECK_EQ(json_int(root, "i", 0), 7);
    CHECK_EQ(json_bool(root, "b", false), true);
    CHECK_EQ(json_bool(root, "s", true), true);
    CHECK_EQ(json_string(root, "s", "yok"), "x");
    CHECK(json_is_null(root, "n"));
    CHECK_NEAR(json_double(root, "yok", 3.5), 3.5, 1e-12);
    CHECK_EQ(json_string(root, "yok", "varsayılan"), "varsayılan");
    CHECK(json_object(root, "o") != nullptr);
    CHECK(json_array(root, "a") != nullptr);
    CHECK(!JsonDoc::parse("{bozuk").has_value());
}

TEST(config_env_paths) {
    pctest::TempDir tmp;
    pctest::EnvVar e1("PC_POWER_DATA_DIR", (tmp.path / "data").string());
    pctest::EnvVar e2("PC_POWER_CONFIG_DIR", (tmp.path / "conf").string());
    pctest::EnvVar e3("PC_POWER_RUNTIME_DIR", (tmp.path / "run").string());
    pctest::EnvVar e4("PC_POWER_RAPL_DIR", (tmp.path / "rapl").string());
    CHECK_EQ(data_dir(), tmp.path / "data");
    CHECK_EQ(db_path(), tmp.path / "data" / "power.db");
    CHECK_EQ(config_path(), tmp.path / "conf" / "config.json");
    CHECK_EQ(state_path(), tmp.path / "run" / "state.json");
    CHECK_EQ(rapl_json_path(), tmp.path / "rapl" / "rapl.json");
    CHECK_EQ(ensure_runtime_dir(), tmp.path / "run");
    CHECK(std::filesystem::is_directory(tmp.path / "run"));
}

TEST(config_defaults_created_and_loaded) {
    pctest::TempDir tmp;
    const auto path = tmp.path / "sub" / "config.json";
    Config loaded = load_config(path);
    CHECK(std::filesystem::is_regular_file(path));
    CHECK_EQ(loaded.tariff_try_per_kwh, 0.0);
    CHECK(loaded.panel_show_watts);
    CHECK_NEAR(loaded.estimates.board_base_w, 14.0, 1e-12);
    loaded.tariff_try_per_kwh = 3.25;
    loaded.panel_show_watts = false;
    loaded.estimates.board_base_w = 20.0;
    save_config(loaded, path);
    Config again = load_config(path);
    CHECK_NEAR(again.tariff_try_per_kwh, 3.25, 1e-12);
    CHECK(!again.panel_show_watts);
    CHECK_NEAR(again.estimates.board_base_w, 20.0, 1e-12);
    CHECK_NEAR(again.estimates.fans_w, 6.0, 1e-12);
}

TEST(config_invalid_values_fall_back) {
    const std::string raw = R"({
      "tariff_try_per_kwh": -5,
      "panel_show_watts": "yes",
      "unknown": 1,
      "estimates": {
        "fans_w": "çok",
        "board_base_w": 18.5,
        "nvme_active_throughput_mbps": 0,
        "ram_idle_w_per_dimm": true,
        "sacma": 123
      }
    })";
    auto parsed = parse_config_json(raw);
    CHECK(parsed.has_value());
    if (!parsed) return;
    CHECK_NEAR(parsed->tariff_try_per_kwh, 0.0, 1e-12);
    CHECK(parsed->panel_show_watts);
    CHECK_NEAR(parsed->estimates.board_base_w, 18.5, 1e-12);
    CHECK_NEAR(parsed->estimates.fans_w, 6.0, 1e-12);
    CHECK_NEAR(parsed->estimates.nvme_active_throughput_mbps, 1000.0, 1e-12);
    CHECK_NEAR(parsed->estimates.ram_idle_w_per_dimm, 2.2, 1e-12);
}

TEST(config_corrupt_file_is_not_overwritten) {
    pctest::TempDir tmp;
    const auto path = tmp.path / "config.json";
    pctest::write_file(path, "{bozuk json");
    const Config loaded = load_config(path);
    CHECK_NEAR(loaded.tariff_try_per_kwh, 0.0, 1e-12);
    CHECK_EQ(read_text_file(path).value_or(""), "{bozuk json");
    CHECK(!config_mtime(tmp.path / "yok.json").has_value());
}

TEST(config_mtime_changes_after_save) {
    pctest::TempDir tmp;
    const auto path = tmp.path / "config.json";
    Config cfg = load_config(path);
    const auto first = config_mtime(path);
    CHECK(first.has_value());
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    cfg.tariff_try_per_kwh = 1.5;
    save_config(cfg, path);
    const auto second = config_mtime(path);
    CHECK(second.has_value());
    CHECK(first.has_value() && second.has_value() && *first != *second);
    auto reparsed = parse_config_json(read_text_file(path).value_or(""));
    CHECK(reparsed.has_value());
    if (reparsed) CHECK_NEAR(reparsed->tariff_try_per_kwh, 1.5, 1e-12);
}

TEST(atomic_write_sets_mode_and_creates_dirs) {
    pctest::TempDir tmp;
    const auto path = tmp.path / "a" / "b" / "f.txt";
    write_text_atomic(path, "merhaba", 0640);
    CHECK_EQ(read_text_file(path).value_or(""), "merhaba");
    CHECK_EQ(static_cast<int>(std::filesystem::status(path).permissions() & std::filesystem::perms::all), 0640);
}
