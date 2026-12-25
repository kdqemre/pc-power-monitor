#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include "common.hpp"
#include "harness.hpp"
#include "json_util.hpp"
#include "rapl_core.hpp"
#include "test_util.hpp"

using namespace pcpower;
namespace fs = std::filesystem;

namespace {

fs::path make_fake_rapl(const fs::path& root, uint64_t energy = 1'000'000,
                        uint64_t max_range = 10'000'000) {
    const fs::path pkg = root / "intel-rapl:0";
    pctest::write_file(pkg / "name", "package-0\n");
    pctest::write_file(pkg / "energy_uj", std::to_string(energy) + "\n");
    pctest::write_file(pkg / "max_energy_range_uj", std::to_string(max_range) + "\n");
    const fs::path core = root / "intel-rapl:0:0";
    pctest::write_file(core / "name", "core\n");
    pctest::write_file(core / "energy_uj", std::to_string(energy / 2) + "\n");
    pctest::write_file(core / "max_energy_range_uj", std::to_string(max_range) + "\n");
    return pkg;
}

}  // namespace

TEST(rapl_compute_power_and_wrap_around) {
    const std::map<std::string, std::pair<uint64_t, uint64_t>> previous = {
        {"a", {1'000'000, 10'000'000}},
        {"b", {9'500'000, 10'000'000}},
        {"c", {100'000, 1'000'000}},
    };
    const std::map<std::string, uint64_t> current = {
        {"a", 3'000'000}, {"b", 500'000}, {"c", 900'000}};
    const auto powers = compute_rapl_powers(previous, current, 0.5);
    CHECK_NEAR(powers.at("a"), 4.0, 1e-9);
    CHECK_NEAR(powers.at("b"), 2.0, 1e-9);
    CHECK_NEAR(powers.at("c"), 1.6, 1e-9);
}

TEST(rapl_compute_invalid_dt_missing_key_and_no_wrap_limit) {
    const std::map<std::string, std::pair<uint64_t, uint64_t>> previous = {
        {"a", {10, 100}}, {"b", {50, 0}}};
    CHECK(compute_rapl_powers(previous, {{"a", 20}, {"b", 5}}, 0.0).empty());
    CHECK(compute_rapl_powers(previous, {{"a", 20}, {"b", 5}}, -1.0).empty());
    const auto powers = compute_rapl_powers(previous, {{"a", 20}}, 1.0);
    CHECK_EQ(powers.size(), size_t(1));
    CHECK_NEAR(powers.at("a"), 10e-6, 1e-12);
    CHECK(compute_rapl_powers({{"b", {50, 0}}}, {{"b", 5}}, 1.0).empty());
}

TEST(rapl_payload_aggregation_and_json) {
    const std::map<std::string, RaplDomain> domains = {
        {"p0", {"package-0", {}, 0}},
        {"p1", {"package-1", {}, 0}},
        {"core", {"core", {}, 0}},
        {"dram", {"dram", {}, 0}},
        {"psys", {"psys", {}, 0}},
    };
    const std::map<std::string, double> powers = {
        {"p0", 40.0}, {"p1", 35.5}, {"core", 60.0}, {"dram", 2.25}, {"psys", 120.0}};
    const auto payload = build_rapl_payload(domains, powers, 1234.5);
    CHECK(payload.has_value());
    if (!payload) return;
    CHECK_NEAR(payload->package_w, 75.5, 1e-9);
    CHECK(payload->dram_w.has_value() && std::fabs(*payload->dram_w - 2.25) < 1e-9);
    CHECK(payload->psys_w.has_value() && std::fabs(*payload->psys_w - 120.0) < 1e-9);
    CHECK_NEAR(payload->domains.at("core"), 60.0, 1e-9);
    const std::string json = payload->to_json();
    auto doc = JsonDoc::parse(json);
    CHECK(doc.has_value());
    if (doc) {
        JsonObject* root = doc->root_object();
        CHECK(root != nullptr);
        CHECK(json_bool(root, "available", false));
        CHECK_NEAR(json_double(root, "package_w", 0.0), 75.5, 1e-9);
        CHECK_NEAR(json_double(root, "dram_w", 0.0), 2.25, 1e-9);
        CHECK_NEAR(json_double(root, "psys_w", 0.0), 120.0, 1e-9);
        CHECK_NEAR(json_double(root, "ts", 0.0), 1234.5, 1e-6);
    }
    CHECK(!build_rapl_payload({{"core", {"core", {}, 0}}}, {{"core", 10.0}}, 1.0).has_value());
}

TEST(rapl_discover_domains) {
    pctest::TempDir tmp;
    make_fake_rapl(tmp.path);
    const auto domains = discover_rapl_domains(tmp.path);
    CHECK_EQ(domains.size(), size_t(2));
    bool found_pkg = false;
    bool found_core = false;
    for (const auto& [key, domain] : domains) {
        if (domain.name == "package-0") {
            found_pkg = true;
            CHECK_EQ(domain.max_range, uint64_t(10'000'000));
        }
        if (domain.name == "core") found_core = true;
    }
    CHECK(found_pkg && found_core);
    const auto energies = read_rapl_energies(domains);
    CHECK_EQ(energies.size(), size_t(2));
    CHECK_EQ(energies.at((tmp.path / "intel-rapl:0").string()), uint64_t(1'000'000));
}

TEST(rapl_parse_dmidecode) {
    const std::string text =
        "Memory Device\n        Size: 48 GB\n        Type: DDR5\n"
        "Memory Device\n        Size: No Module Installed\n"
        "Memory Device\n        Size: 48 GB\n"
        "Memory Device\n        Size: 0 MB\n";
    const auto info = parse_dmidecode_memory(text);
    CHECK(info.has_value());
    if (info) {
        CHECK_EQ(info->dimm_count, 2);
        CHECK_NEAR(info->ram_total_gb, 96.0, 1e-9);
    }
    const auto mb = parse_dmidecode_memory("Size: 16384 MB\n");
    CHECK(mb.has_value());
    if (mb) {
        CHECK_EQ(mb->dimm_count, 1);
        CHECK_NEAR(mb->ram_total_gb, 16.0, 1e-9);
    }
    CHECK(!parse_dmidecode_memory("boş").has_value());
}

TEST(rapl_run_once_from_rising_counter) {
    pctest::TempDir tmp;
    const fs::path powercap = tmp.path / "powercap";
    const fs::path runtime = tmp.path / "runtime";
    const fs::path pkg = make_fake_rapl(powercap, 1'000'000);
    std::thread updater([powercap, pkg]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        pctest::write_file(pkg / "energy_uj", "2500000\n");
        pctest::write_file(powercap / "intel-rapl:0:0" / "energy_uj", "1000000\n");
    });
    const int rc = run_rapl_once(powercap, runtime, 0.3, true);
    updater.join();
    CHECK_EQ(rc, 0);
    auto doc = JsonDoc::parse(read_text_file(runtime / "rapl.json").value_or(""));
    CHECK(doc.has_value());
    if (!doc) return;
    JsonObject* root = doc->root_object();
    CHECK(root != nullptr);
    CHECK(json_bool(root, "available", false));
    const double package_w = json_double(root, "package_w", 0.0);
    CHECK(package_w > 3.5 && package_w < 7.0);
    const double core_w = json_double(json_object(root, "domains"), "core", 0.0);
    CHECK_NEAR(core_w, 2.5, 1.5);
    CHECK_EQ(static_cast<int>(fs::status(runtime).permissions() & fs::perms::all), 0755);
    CHECK_EQ(static_cast<int>(fs::status(runtime / "rapl.json").permissions() & fs::perms::all),
             0644);
    CHECK(!fs::exists(runtime / "hardware.json"));
}

TEST(rapl_run_once_without_domains_fails) {
    pctest::TempDir tmp;
    const fs::path empty = tmp.path / "empty";
    const fs::path runtime = tmp.path / "runtime";
    fs::create_directories(empty);
    const int rc = run_rapl_once(empty, runtime, 0.05, true);
    CHECK_EQ(rc, 1);
    CHECK(!fs::exists(runtime / "rapl.json"));
}
