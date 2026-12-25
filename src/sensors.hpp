#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "config.hpp"

namespace pcpower {

struct Component {
    std::string id;
    std::string name;
    double w = 0.0;
    std::string source;
    std::string detail;
    double share = 0.0;
};

struct Powers {
    double cpu = 0.0;
    double gpu = 0.0;
    double ram = 0.0;
    double disk = 0.0;
    double board = 0.0;
    double total() const { return cpu + gpu + ram + disk + board; }
    double get(const std::string& id) const;
};

struct Sample {
    double ts = 0.0;
    Powers powers;
    double total_w = 0.0;
    std::vector<Component> components;
    std::optional<double> cpu_temp_c;
    std::optional<double> gpu_temp_c;
    std::optional<double> gpu_util_pct;
    double cpu_util_pct = 0.0;
    double mem_util_pct = 0.0;
    double nvme_mbps = 0.0;
    int dimm_count = 2;
    int nvme_count = 0;
    std::string dimm_source = "auto";
    std::string cpu_source = "estimated";
    std::string gpu_source = "unavailable";
    std::string gpu_name;
};

// ---------------------------------------------------------------- saf dönüşümler
double estimate_cpu_w(double util_pct, std::optional<double> pl1_w, const Estimates& est);
double ram_power_w(double util_pct, int dimm_count, const Estimates& est);
double board_power_w(double cpu_w, const Estimates& est);

// ---------------------------------------------------------------- dosya/sysfs okuyucuları
std::optional<double> read_cpu_temp(const std::filesystem::path& hwmon_root);
std::optional<double> read_pl1_w(const std::filesystem::path& powercap_root);
std::optional<double> read_rapl_package_w(double now_ts, const std::filesystem::path& rapl_file,
                                          double max_age_s = 3.0);
double read_mem_util_pct(const std::filesystem::path& meminfo_path);
double read_memory_total_gb(const std::filesystem::path& meminfo_path);
double read_mem_util_pct_from_text(const std::string& text);

struct HardwareInfo {
    std::optional<int> dimm_count;
    double ram_total_gb = 0.0;
};
HardwareInfo read_hardware_info(const std::filesystem::path& path);
std::pair<int, std::string> read_dimm_count(const std::filesystem::path& hardware_path,
                                            const std::filesystem::path& meminfo_path);

// ---------------------------------------------------------------- NVMe I/O modeli
class DiskModel {
   public:
    struct Reading {
        double watts = 0.0;
        double mbps = 0.0;
        int count = 0;
    };

    explicit DiskModel(std::optional<std::filesystem::path> root = std::nullopt);
    Reading read(double now_mono, const Estimates& est, bool reset = false);
    const std::vector<std::string>& devices() const { return devices_; }

   private:
    std::filesystem::path root_;
    std::vector<std::string> devices_;
    std::map<std::string, std::pair<long long, double>> previous_;
};

// ---------------------------------------------------------------- NVIDIA NVML (dlopen)
struct GpuReading {
    double power_w = 0.0;
    std::optional<double> temp_c;
    std::optional<double> util_pct;
    std::optional<double> mem_used_mb;
    std::string name;
};

class NvidiaReader {
   public:
    explicit NvidiaReader(bool enabled = true);
    ~NvidiaReader();
    NvidiaReader(const NvidiaReader&) = delete;
    NvidiaReader& operator=(const NvidiaReader&) = delete;

    bool available() const;
    std::optional<GpuReading> read();
    void close();

   private:
    void* lib_ = nullptr;
    void* device_ = nullptr;
    std::string name_;
    int (*init_)(void) = nullptr;
    int (*shutdown_)(void) = nullptr;
    int (*get_handle_)(unsigned int, void**) = nullptr;
    int (*get_power_)(void*, unsigned int*) = nullptr;
    int (*get_temp_)(void*, unsigned int, unsigned int*) = nullptr;
    int (*get_util_)(void*, void*) = nullptr;
    int (*get_memory_)(void*, void*) = nullptr;
    int (*get_name_)(void*, char*, unsigned int) = nullptr;
};

// ---------------------------------------------------------------- CPU yükü
class CpuUtil {
   public:
    explicit CpuUtil(std::filesystem::path stat_path);
    double read();

   private:
    std::filesystem::path path_;
    unsigned long long prev_total_ = 0;
    unsigned long long prev_idle_ = 0;
    bool has_prev_ = false;
};

// ---------------------------------------------------------------- birleşik örnekleyici
class ISampler {
   public:
    virtual ~ISampler() = default;
    virtual Sample read(double now_epoch, double now_mono) = 0;
    virtual void update_config(const Config& config) = 0;
    virtual void close() = 0;
};

class PowerSampler : public ISampler {
   public:
    explicit PowerSampler(const Config& config, bool use_nvml = true);
    ~PowerSampler() override;

    Sample read(double now_epoch, double now_mono) override;
    void update_config(const Config& config) override;
    void close() override;

   private:
    Config config_;
    std::filesystem::path hwmon_root_;
    std::filesystem::path powercap_root_;
    std::filesystem::path meminfo_path_;
    std::filesystem::path hardware_file_;
    std::filesystem::path rapl_file_;
    std::unique_ptr<CpuUtil> cpu_util_;
    DiskModel disks_;
    std::unique_ptr<NvidiaReader> nvml_;
};

}  // namespace pcpower
