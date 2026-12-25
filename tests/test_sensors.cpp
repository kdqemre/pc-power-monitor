#include <cmath>
#include <filesystem>
#include <optional>
#include <string>

#include "config.hpp"
#include "harness.hpp"
#include "sensors.hpp"
#include "test_util.hpp"

using namespace pcpower;
namespace fs = std::filesystem;

namespace {

void make_hwmon(const fs::path& root) {
    pctest::write_file(root / "hwmon0" / "name", "acpitz\n");
    pctest::write_file(root / "hwmon0" / "temp1_input", "30000\n");
    pctest::write_file(root / "hwmon1" / "name", "coretemp\n");
    pctest::write_file(root / "hwmon1" / "temp1_label", "Package id 0\n");
    pctest::write_file(root / "hwmon1" / "temp1_input", "56000\n");
    pctest::write_file(root / "hwmon1" / "temp2_input", "47000\n");
}

void make_powercap(const fs::path& root) {
    pctest::write_file(root / "intel-rapl:0" / "name", "package-0\n");
    pctest::write_file(root / "intel-rapl:0" / "constraint_0_power_limit_uw", "100000000\n");
    pctest::write_file(root / "intel-rapl:0:0" / "name", "core\n");
    pctest::write_file(root / "intel-rapl:0:0" / "constraint_0_power_limit_uw", "0\n");
}

std::string disk_stat(long long read_sectors, long long write_sectors) {
    long long fields[17] = {0};
    fields[0] = 10;
    fields[2] = read_sectors;
    fields[4] = 20;
    fields[6] = write_sectors;
    std::string out;
    for (int i = 0; i < 17; ++i) {
        if (i > 0) out.push_back(' ');
        out += std::to_string(fields[i]);
    }
    out.push_back('\n');
    return out;
}

const Component* find_component(const Sample& sample, const std::string& id) {
    for (const auto& component : sample.components) {
        if (component.id == id) return &component;
    }
    return nullptr;
}

}  // namespace

TEST(sensor_conversion_formulas) {
    Estimates est;
    CHECK_NEAR(estimate_cpu_w(0, std::nullopt, est), 10.0, 1e-9);
    CHECK_NEAR(estimate_cpu_w(-20, std::nullopt, est), 10.0, 1e-9);
    CHECK_NEAR(estimate_cpu_w(100, std::nullopt, est), 100.0, 1e-9);
    CHECK_NEAR(estimate_cpu_w(250, 100.0, est), 100.0, 1e-9);
    const double mid = estimate_cpu_w(50, 100.0, est);
    CHECK(mid > 45.0 && mid < 60.0);
    CHECK(estimate_cpu_w(80, 100.0, est) > mid);
    CHECK_NEAR(estimate_cpu_w(50, 150.0, est), 10.0 + 140.0 * std::pow(0.5, 1.15), 1e-9);

    CHECK_NEAR(ram_power_w(0, 2, est), 4.4, 1e-9);
    CHECK_NEAR(ram_power_w(20, 2, est), 5.6, 1e-9);
    CHECK_NEAR(ram_power_w(150, 4, est), 4 * 5.2, 1e-9);
    CHECK_NEAR(ram_power_w(50, 0, est), 1 * (2.2 + 1.5), 1e-9);

    Estimates board;
    CHECK_NEAR(board_power_w(40.0, board), 24.0, 1e-9);
    CHECK_NEAR(board_power_w(0.0, board), 20.0, 1e-9);
    CHECK_NEAR(board_power_w(-5.0, board), 20.0, 1e-9);
}

TEST(cpu_temp_prefers_package_label) {
    pctest::TempDir tmp;
    make_hwmon(tmp.path);
    const auto value = read_cpu_temp(tmp.path);
    CHECK(value.has_value());
    if (value) CHECK_NEAR(*value, 56.0, 1e-9);
    CHECK(!read_cpu_temp(tmp.path / "yok").has_value());
}

TEST(cpu_temp_falls_back_to_temp1_then_max) {
    pctest::TempDir tmp;
    const fs::path h = tmp.path / "hwmon3";
    pctest::write_file(h / "name", "coretemp\n");
    pctest::write_file(h / "temp1_input", "51000\n");
    pctest::write_file(h / "temp2_input", "47000\n");
    auto t = read_cpu_temp(tmp.path);
    CHECK(t.has_value() && std::fabs(*t - 51.0) < 1e-9);
    fs::remove(h / "temp1_input");
    t = read_cpu_temp(tmp.path);
    CHECK(t.has_value() && std::fabs(*t - 47.0) < 1e-9);
}

TEST(pl1_reads_only_package_domains_and_sums) {
    pctest::TempDir tmp;
    make_powercap(tmp.path);
    auto pl1 = read_pl1_w(tmp.path);
    CHECK(pl1.has_value());
    if (pl1) CHECK_NEAR(*pl1, 100.0, 1e-9);
    pctest::write_file(tmp.path / "intel-rapl:1" / "name", "package-1\n");
    pctest::write_file(tmp.path / "intel-rapl:1" / "constraint_0_power_limit_uw", "50000000\n");
    pl1 = read_pl1_w(tmp.path);
    CHECK(pl1.has_value());
    if (pl1) CHECK_NEAR(*pl1, 150.0, 1e-9);
    pctest::write_file(tmp.path / "intel-rapl:0" / "constraint_0_power_limit_uw", "0\n");
    pctest::write_file(tmp.path / "intel-rapl:1" / "constraint_0_power_limit_uw", "0\n");
    CHECK(!read_pl1_w(tmp.path).has_value());
}

TEST(rapl_file_freshness_and_validity) {
    pctest::TempDir tmp;
    const fs::path path = tmp.path / "rapl.json";
    pctest::write_file(path, R"({"ts":1000.0,"available":true,"package_w":42.5})");
    auto value = read_rapl_package_w(1001.0, path);
    CHECK(value.has_value() && std::fabs(*value - 42.5) < 1e-9);
    CHECK(read_rapl_package_w(1003.0, path, 3.0).has_value());
    CHECK(!read_rapl_package_w(1003.1, path, 3.0).has_value());
    CHECK(!read_rapl_package_w(999.0, path).has_value());
    pctest::write_file(path, R"({"ts":1000.0,"available":false,"package_w":42.5})");
    CHECK(!read_rapl_package_w(1001.0, path).has_value());
    pctest::write_file(path, R"({"ts":1000.0,"available":true,"package_w":-1})");
    CHECK(!read_rapl_package_w(1001.0, path).has_value());
    pctest::write_file(path, R"({"ts":1000.0,"available":true})");
    CHECK(!read_rapl_package_w(1001.0, path).has_value());
    pctest::write_file(path, "{bozuk");
    CHECK(!read_rapl_package_w(1001.0, path).has_value());
    fs::remove(path);
    CHECK(!read_rapl_package_w(1001.0, path).has_value());
}

TEST(memory_util_and_dimm_count) {
    pctest::TempDir tmp;
    const fs::path mem = tmp.path / "meminfo";
    const fs::path hw = tmp.path / "hardware.json";
    pctest::write_file(mem, "MemTotal: 100663296 kB\nMemAvailable: 80530637 kB\n");
    CHECK_NEAR(read_mem_util_pct(mem), 20.0, 0.01);
    auto dimm = read_dimm_count(hw, mem);
    CHECK_EQ(dimm.first, 2);
    CHECK_EQ(dimm.second, std::string("auto"));
    pctest::write_file(mem, "MemTotal: 134217728 kB\nMemAvailable: 67108864 kB\n");
    CHECK_NEAR(read_mem_util_pct(mem), 50.0, 0.01);
    dimm = read_dimm_count(hw, mem);
    CHECK_EQ(dimm.first, 4);
    CHECK_EQ(dimm.second, std::string("auto"));
    pctest::write_file(hw, R"({"dimm_count":2,"ram_total_gb":96})");
    dimm = read_dimm_count(hw, mem);
    CHECK_EQ(dimm.first, 2);
    CHECK_EQ(dimm.second, std::string("dmidecode"));
    pctest::write_file(hw, R"({"dimm_count":0})");
    dimm = read_dimm_count(hw, mem);
    CHECK_EQ(dimm.first, 4);
    CHECK_EQ(dimm.second, std::string("auto"));
    pctest::write_file(hw, "bozuk");
    CHECK_EQ(read_dimm_count(hw, mem).first, 4);
    pctest::write_file(mem, "MemTotal: 1000 kB\nMemAvailable: 800 kB\n");
    CHECK_NEAR(read_mem_util_pct(mem), 20.0, 1e-9);
}

TEST(disk_model_idle_throughput_cap_and_reset) {
    pctest::TempDir tmp;
    const fs::path root = tmp.path;
    const fs::path nvme = root / "nvme0n1";
    pctest::write_file(nvme / "stat", disk_stat(1000, 2000));
    DiskModel model(root);
    CHECK_EQ(model.devices().size(), size_t(1));
    Estimates est;
    auto r = model.read(10.0, est);
    CHECK_EQ(r.count, 1);
    CHECK_NEAR(r.watts, 1.5, 1e-9);
    CHECK_NEAR(r.mbps, 0.0, 1e-9);

    pctest::write_file(nvme / "stat", disk_stat(1000 + 1'000'000, 2000));
    r = model.read(11.0, est);
    CHECK_NEAR(r.mbps, 512.0, 1e-6);
    CHECK_NEAR(r.watts, 1.5 + 3.5 * 0.512, 1e-6);

    pctest::write_file(nvme / "stat", disk_stat(1000 + 1'000'000, 2000 + 4'000'000));
    r = model.read(12.0, est);
    CHECK_NEAR(r.mbps, 2048.0, 1e-6);
    CHECK_NEAR(r.watts, 1.5 + 3.5, 1e-9);

    pctest::write_file(nvme / "stat", disk_stat(10, 20));
    r = model.read(13.0, est);
    CHECK_NEAR(r.mbps, 0.0, 1e-9);
    CHECK_NEAR(r.watts, 1.5, 1e-9);
}

TEST(disk_model_multiple_and_empty) {
    pctest::TempDir tmp;
    const fs::path root = tmp.path / "block";
    pctest::write_file(root / "nvme0n1" / "stat", disk_stat(0, 0));
    pctest::write_file(root / "nvme1n1" / "stat", disk_stat(0, 0));
    Estimates est;
    DiskModel model(root);
    auto r = model.read(10.0, est);
    CHECK_EQ(r.count, 2);
    CHECK_NEAR(r.watts, 3.0, 1e-9);
    const fs::path empty = tmp.path / "empty";
    fs::create_directories(empty);
    DiskModel none(empty);
    r = none.read(10.0, est);
    CHECK_EQ(r.count, 0);
    CHECK_NEAR(r.watts, 0.0, 1e-9);
}

TEST(cpu_util_parse_and_delta) {
    pctest::TempDir tmp;
    const fs::path stat = tmp.path / "stat";
    pctest::write_file(stat, "cpu  100 0 100 800 0 0 0 0 0\ncpu0 1 2 3 4\n");
    CpuUtil util(stat);
    CHECK_NEAR(util.read(), 0.0, 1e-9);  // ilk okuma referans
    pctest::write_file(stat, "cpu  150 0 150 900 0 0 0 0 0\n");
    CHECK_NEAR(util.read(), 50.0, 1e-9);
    pctest::write_file(stat, "bozuk\n");
    CHECK_NEAR(util.read(), 0.0, 1e-9);
}

TEST(power_sampler_measured_rapl_components_and_total) {
    pctest::TempDir tmp;
    const fs::path hwmon = tmp.path / "hwmon";
    const fs::path powercap = tmp.path / "powercap";
    const fs::path sysblock = tmp.path / "sysblock";
    const fs::path meminfo = tmp.path / "meminfo";
    const fs::path hardware = tmp.path / "hardware.json";
    const fs::path rapl = tmp.path / "rapl.json";
    make_hwmon(hwmon);
    make_powercap(powercap);
    pctest::write_file(sysblock / "nvme0n1" / "stat", disk_stat(500000, 250000));
    pctest::write_file(meminfo, "MemTotal: 100000 kB\nMemAvailable: 80000 kB\n");
    pctest::write_file(hardware, R"({"dimm_count":2})");
    pctest::write_file(rapl, R"({"ts":1000.0,"available":true,"package_w":41.2})");
    pctest::EnvVar e1("PC_POWER_HWMON_DIR", hwmon.string());
    pctest::EnvVar e2("PC_POWER_POWERCAP_DIR", powercap.string());
    pctest::EnvVar e3("PC_POWER_SYS_BLOCK", sysblock.string());
    pctest::EnvVar e4("PC_POWER_MEMINFO", meminfo.string());
    pctest::EnvVar e5("PC_POWER_RAPL_DIR", tmp.path.string());
    pctest::EnvVar e6("PC_POWER_NO_NVML", "1");
    PowerSampler sampler(normalize_config(Config{}), false);
    const Sample sample = sampler.read(1000.5, 100.0);
    CHECK_EQ(sample.cpu_source, std::string("measured"));
    CHECK_NEAR(sample.powers.cpu, 41.2, 1e-9);
    CHECK_NEAR(sample.powers.ram, 5.6, 1e-9);
    CHECK_NEAR(sample.powers.disk, 1.5, 1e-9);
    CHECK_NEAR(sample.powers.board, 24.12, 1e-9);
    CHECK_NEAR(sample.powers.gpu, 0.0, 1e-9);
    CHECK_NEAR(sample.total_w, 41.2 + 5.6 + 1.5 + 24.12, 1e-9);
    double sum = 0.0;
    for (const auto& c : sample.components) sum += c.w;
    CHECK_NEAR(sample.total_w, sum, 1e-9);
    CHECK_EQ(sample.components.size(), size_t(4));
    if (sample.components.size() == 4) {
        CHECK_EQ(sample.components[0].id, std::string("cpu"));
        CHECK_EQ(sample.components[1].id, std::string("ram"));
        CHECK_EQ(sample.components[2].id, std::string("disk"));
        CHECK_EQ(sample.components[3].id, std::string("board"));
    }
    const Component* cpu = find_component(sample, "cpu");
    CHECK(cpu != nullptr && cpu->source == "measured" && cpu->detail.find("Intel RAPL") != std::string::npos);
    CHECK(sample.cpu_temp_c.has_value() && std::fabs(*sample.cpu_temp_c - 56.0) < 1e-9);
    CHECK_EQ(sample.gpu_source, std::string("unavailable"));
    CHECK(!sample.gpu_temp_c.has_value());
    CHECK_EQ(sample.dimm_count, 2);
    CHECK_EQ(sample.nvme_count, 1);
}

TEST(power_sampler_stale_rapl_falls_back_and_disk_updates) {
    pctest::TempDir tmp;
    const fs::path hwmon = tmp.path / "hwmon";
    const fs::path powercap = tmp.path / "powercap";
    const fs::path sysblock = tmp.path / "sysblock";
    const fs::path meminfo = tmp.path / "meminfo";
    const fs::path hardware = tmp.path / "hardware.json";
    make_hwmon(hwmon);
    make_powercap(powercap);
    pctest::write_file(sysblock / "nvme0n1" / "stat", disk_stat(500000, 250000));
    pctest::write_file(meminfo, "MemTotal: 100000 kB\nMemAvailable: 80000 kB\n");
    pctest::write_file(hardware, R"({"dimm_count":2})");
    pctest::write_file(tmp.path / "rapl.json", R"({"ts":1000.0,"available":true,"package_w":41.2})");
    pctest::EnvVar e1("PC_POWER_HWMON_DIR", hwmon.string());
    pctest::EnvVar e2("PC_POWER_POWERCAP_DIR", powercap.string());
    pctest::EnvVar e3("PC_POWER_SYS_BLOCK", sysblock.string());
    pctest::EnvVar e4("PC_POWER_MEMINFO", meminfo.string());
    pctest::EnvVar e5("PC_POWER_RAPL_DIR", tmp.path.string());
    pctest::EnvVar e6("PC_POWER_NO_NVML", "1");
    PowerSampler sampler(normalize_config(Config{}), false);
    sampler.read(1000.5, 100.0);  // disk referansı
    pctest::write_file(sysblock / "nvme0n1" / "stat", disk_stat(1'500'000, 250000));
    const Sample sample = sampler.read(1005.0, 105.0);
    CHECK_EQ(sample.cpu_source, std::string("estimated"));
    const double cpu_w = sample.powers.cpu;
    CHECK(cpu_w >= 10.0 && cpu_w <= 100.0);
    CHECK(sample.components[0].detail.rfind("Tahmin · yük %", 0) == 0);
    CHECK_NEAR(sample.powers.board, 20.0 + 0.1 * cpu_w, 1e-9);
    const double expected_disk = 1.5 + 3.5 * ((1'000'000.0 * 512.0 / 5.0 / 1e6) / 1000.0);
    CHECK_NEAR(sample.powers.disk, expected_disk, 1e-6);
    CHECK_NEAR(sample.total_w, cpu_w + 5.6 + expected_disk + (20.0 + 0.1 * cpu_w), 1e-9);
}

TEST(power_sampler_missing_hardware_and_empty_disk_root) {
    pctest::TempDir tmp;
    const fs::path hwmon = tmp.path / "hwmon";
    const fs::path powercap = tmp.path / "powercap";
    const fs::path empty_block = tmp.path / "emptyblock";
    const fs::path meminfo = tmp.path / "meminfo";
    const fs::path rapl_dir = tmp.path / "rapl";
    make_hwmon(hwmon);
    make_powercap(powercap);
    fs::create_directories(empty_block);
    fs::create_directories(rapl_dir);
    pctest::write_file(meminfo, "MemTotal: 100000 kB\nMemAvailable: 80000 kB\n");
    pctest::write_file(rapl_dir / "rapl.json", R"({"ts":1000.0,"available":true,"package_w":41.2})");
    pctest::EnvVar e1("PC_POWER_HWMON_DIR", hwmon.string());
    pctest::EnvVar e2("PC_POWER_POWERCAP_DIR", powercap.string());
    pctest::EnvVar e3("PC_POWER_SYS_BLOCK", empty_block.string());
    pctest::EnvVar e4("PC_POWER_MEMINFO", meminfo.string());
    pctest::EnvVar e5("PC_POWER_RAPL_DIR", rapl_dir.string());
    pctest::EnvVar e6("PC_POWER_NO_NVML", "1");
    PowerSampler sampler(normalize_config(Config{}), false);
    const Sample sample = sampler.read(1000.5, 100.0);
    CHECK_EQ(sample.dimm_count, 2);
    CHECK_EQ(sample.dimm_source, std::string("auto"));
    CHECK_EQ(sample.nvme_count, 0);
    CHECK_NEAR(sample.powers.disk, 0.0, 1e-9);
    CHECK_EQ(sample.components.size(), size_t(3));
    if (sample.components.size() == 3) {
        CHECK_EQ(sample.components[0].id, std::string("cpu"));
        CHECK_EQ(sample.components[1].id, std::string("ram"));
        CHECK_EQ(sample.components[2].id, std::string("board"));
    }
    CHECK_NEAR(sample.total_w, 41.2 + 5.6 + 24.12, 1e-9);
}

TEST(power_sampler_config_update_affects_model) {
    pctest::TempDir tmp;
    const fs::path hwmon = tmp.path / "hwmon";
    const fs::path powercap = tmp.path / "powercap";
    const fs::path sysblock = tmp.path / "sysblock";
    const fs::path meminfo = tmp.path / "meminfo";
    make_hwmon(hwmon);
    make_powercap(powercap);
    pctest::write_file(sysblock / "nvme0n1" / "stat", disk_stat(500000, 250000));
    pctest::write_file(meminfo, "MemTotal: 100000 kB\nMemAvailable: 80000 kB\n");
    pctest::write_file(tmp.path / "hardware.json", R"({"dimm_count":2})");
    pctest::write_file(tmp.path / "rapl.json", R"({"ts":1000.0,"available":true,"package_w":41.2})");
    pctest::EnvVar e1("PC_POWER_HWMON_DIR", hwmon.string());
    pctest::EnvVar e2("PC_POWER_POWERCAP_DIR", powercap.string());
    pctest::EnvVar e3("PC_POWER_SYS_BLOCK", sysblock.string());
    pctest::EnvVar e4("PC_POWER_MEMINFO", meminfo.string());
    pctest::EnvVar e5("PC_POWER_RAPL_DIR", tmp.path.string());
    pctest::EnvVar e6("PC_POWER_NO_NVML", "1");
    PowerSampler sampler(normalize_config(Config{}), false);
    sampler.read(1000.5, 100.0);
    Config cfg = normalize_config(Config{});
    cfg.estimates.board_base_w = 30.0;
    cfg.estimates.fans_w = 10.0;
    cfg.estimates.vrm_loss_ratio = 0.0;
    sampler.update_config(cfg);
    const Sample sample = sampler.read(1000.5, 100.0);
    CHECK_NEAR(sample.powers.board, 40.0, 1e-9);
    CHECK_NEAR(sample.total_w, 41.2 + 5.6 + 1.5 + 40.0, 1e-9);
}
