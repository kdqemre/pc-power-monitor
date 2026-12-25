#include "sensors.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <sstream>

#include <sys/sysinfo.h>

#include "common.hpp"
#include "json_util.hpp"

namespace pcpower {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string trim_copy(std::string value) {
    auto is_space = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    size_t begin = 0;
    while (begin < value.size() && is_space(static_cast<unsigned char>(value[begin]))) ++begin;
    size_t end = value.size();
    while (end > begin && is_space(static_cast<unsigned char>(value[end - 1]))) --end;
    return value.substr(begin, end - begin);
}

std::optional<double> read_double_file(const std::filesystem::path& path) {
    const auto text = read_text_file(path);
    if (!text) return std::nullopt;
    const std::string trimmed = trim_copy(*text);
    if (trimmed.empty()) return std::nullopt;
    char* end = nullptr;
    errno = 0;
    const double value = std::strtod(trimmed.c_str(), &end);
    if (end == trimmed.c_str() || *end != '\0' || !std::isfinite(value)) return std::nullopt;
    return value;
}

std::optional<std::string> read_trimmed(const std::filesystem::path& path) {
    const auto text = read_text_file(path);
    if (!text) return std::nullopt;
    return trim_copy(*text);
}

double clamp_value(double value, double low, double high) {
    return std::max(low, std::min(high, value));
}

std::string component_name(const std::string& id) {
    if (id == "cpu") return "İşlemci";
    if (id == "gpu") return "Ekran kartı";
    if (id == "ram") return "RAM";
    if (id == "disk") return "NVMe diskler";
    if (id == "board") return "Anakart + fan";
    return id;
}

Component make_component(const std::string& id, double watts, const std::string& source,
                         const std::string& detail) {
    return Component{id, component_name(id), std::max(0.0, watts), source, detail, 0.0};
}

// NVML ABI yapıları (nvml.h'deki sıralamayla aynı; başlık dosyasına ihtiyaç yok).
struct NvmlUtilization {
    unsigned int gpu;
    unsigned int memory;
};
struct NvmlMemory {
    unsigned long long total;
    unsigned long long free;
    unsigned long long used;
};

template <typename T>
T load_symbol(void* lib, const char* name) {
    return reinterpret_cast<T>(dlsym(lib, name));
}

std::map<std::string, double> parse_meminfo(const std::filesystem::path& path) {
    std::map<std::string, double> values;
    const auto text = read_text_file(path);
    if (!text) return values;
    std::istringstream input(*text);
    std::string line;
    while (std::getline(input, line)) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = trim_copy(line.substr(0, colon));
        std::istringstream rest(line.substr(colon + 1));
        double value = 0.0;
        if (rest >> value && std::isfinite(value)) values[key] = value;
    }
    return values;
}

}  // namespace

double Powers::get(const std::string& id) const {
    if (id == "cpu") return cpu;
    if (id == "gpu") return gpu;
    if (id == "ram") return ram;
    if (id == "disk") return disk;
    if (id == "board") return board;
    return 0.0;
}

double estimate_cpu_w(double util_pct, std::optional<double> pl1_w, const Estimates& est) {
    const double idle = std::max(0.0, est.cpu_idle_w);
    double limit = pl1_w.has_value() && *pl1_w > 0.0 ? *pl1_w : est.cpu_default_pl1_w;
    limit = std::max(limit, idle + 1.0);
    const double util = clamp_value(util_pct, 0.0, 100.0) / 100.0;
    return idle + (limit - idle) * std::pow(util, 1.15);
}

double ram_power_w(double util_pct, int dimm_count, const Estimates& est) {
    const int count = std::max(1, dimm_count);
    const double util = clamp_value(util_pct, 0.0, 100.0) / 100.0;
    return count * (std::max(0.0, est.ram_idle_w_per_dimm) +
                    std::max(0.0, est.ram_load_w_per_dimm) * util);
}

double board_power_w(double cpu_w, const Estimates& est) {
    return std::max(0.0, est.board_base_w) + std::max(0.0, est.fans_w) +
           std::max(0.0, cpu_w) * std::max(0.0, est.vrm_loss_ratio);
}

std::optional<double> read_cpu_temp(const std::filesystem::path& hwmon_root) {
    std::error_code ec;
    if (!std::filesystem::is_directory(hwmon_root, ec)) return std::nullopt;
    std::vector<std::filesystem::path> entries;
    for (const auto& entry : std::filesystem::directory_iterator(hwmon_root, ec)) {
        if (entry.is_directory(ec)) entries.push_back(entry.path());
    }
    std::sort(entries.begin(), entries.end());
    for (const auto& hwmon : entries) {
        const auto name = read_trimmed(hwmon / "name");
        if (!name || *name != "coretemp") continue;
        std::map<std::string, double> temps;
        std::map<std::string, std::string> labels;
        std::error_code dir_ec;
        for (const auto& entry : std::filesystem::directory_iterator(hwmon, dir_ec)) {
            const std::string filename = entry.path().filename().string();
            if (filename.rfind("temp", 0) != 0) continue;
            const std::string suffix = "_input";
            if (filename.size() <= suffix.size() ||
                filename.compare(filename.size() - suffix.size(), suffix.size(), suffix) != 0) {
                continue;
            }
            const std::string prefix = filename.substr(0, filename.size() - suffix.size());
            const auto raw = read_double_file(entry.path());
            if (!raw) continue;
            temps[prefix] = *raw / 1000.0;
            labels[prefix] = read_trimmed(hwmon / (prefix + "_label")).value_or("");
        }
        if (temps.empty()) continue;
        for (const auto& [prefix, label] : labels) {
            std::string lower = label;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lower.find("package") != std::string::npos) return temps[prefix];
        }
        if (temps.count("temp1")) return temps["temp1"];
        double maximum = temps.begin()->second;
        for (const auto& [prefix, temp] : temps) maximum = std::max(maximum, temp);
        return maximum;
    }
    return std::nullopt;
}

std::optional<double> read_pl1_w(const std::filesystem::path& powercap_root) {
    std::error_code ec;
    if (!std::filesystem::is_directory(powercap_root, ec)) return std::nullopt;
    std::vector<std::filesystem::path> entries;
    for (const auto& entry : std::filesystem::directory_iterator(powercap_root, ec)) {
        if (entry.is_directory(ec)) entries.push_back(entry.path());
    }
    std::sort(entries.begin(), entries.end());
    double total_limit = 0.0;
    bool found = false;
    for (const auto& entry : entries) {
        const auto name = read_trimmed(entry / "name");
        if (!name || name->rfind("package-", 0) != 0) continue;
        const auto raw = read_double_file(entry / "constraint_0_power_limit_uw");
        if (raw && *raw > 0.0) {
            total_limit += *raw / 1e6;
            found = true;
        }
    }
    return found ? std::optional<double>(total_limit) : std::nullopt;
}

std::optional<double> read_rapl_package_w(double now_ts, const std::filesystem::path& rapl_file,
                                          double max_age_s) {
    const auto text = read_text_file(rapl_file);
    if (!text) return std::nullopt;
    auto doc = JsonDoc::parse(*text);
    if (!doc) return std::nullopt;
    JsonObject* root = doc->root_object();
    if (root == nullptr) return std::nullopt;
    if (!json_bool(root, "available", false)) return std::nullopt;
    if (!json_has(root, "ts") || !json_has(root, "package_w")) return std::nullopt;
    const double ts = json_double(root, "ts", NAN);
    const double package_w = json_double(root, "package_w", NAN);
    if (!std::isfinite(ts) || !std::isfinite(package_w) || package_w < 0.0) return std::nullopt;
    const double age = now_ts - ts;
    if (age < 0.0 || age > max_age_s) return std::nullopt;
    return package_w;
}

double read_mem_util_pct_from_text(const std::string& text) {
    double total = 0.0;
    double available = 0.0;
    bool found_total = false;
    bool found_available = false;
    std::istringstream input(text);
    std::string line;
    while (std::getline(input, line)) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = trim_copy(line.substr(0, colon));
        std::istringstream rest(line.substr(colon + 1));
        double value = 0.0;
        if (!(rest >> value)) continue;
        if (key == "MemTotal") {
            total = value;
            found_total = true;
        } else if (key == "MemAvailable") {
            available = value;
            found_available = true;
        }
    }
    if (found_total && total > 0.0 && found_available) {
        return clamp_value((total - available) / total * 100.0, 0.0, 100.0);
    }
    return 0.0;
}

double read_mem_util_pct(const std::filesystem::path& meminfo_path) {
    const auto text = read_text_file(meminfo_path);
    if (text) {
        const auto values = parse_meminfo(meminfo_path);
        const auto total_it = values.find("MemTotal");
        const auto avail_it = values.find("MemAvailable");
        if (total_it != values.end() && total_it->second > 0.0 && avail_it != values.end()) {
            return clamp_value((total_it->second - avail_it->second) / total_it->second * 100.0,
                               0.0, 100.0);
        }
    }
    struct sysinfo info {};
    if (::sysinfo(&info) == 0 && info.totalram > 0) {
        const double total = static_cast<double>(info.totalram) * info.mem_unit;
        const double free_mem = static_cast<double>(info.freeram + info.bufferram) * info.mem_unit;
        return clamp_value((total - free_mem) / total * 100.0, 0.0, 100.0);
    }
    return 0.0;
}

double read_memory_total_gb(const std::filesystem::path& meminfo_path) {
    const auto values = parse_meminfo(meminfo_path);
    const auto it = values.find("MemTotal");
    if (it == values.end() || it->second <= 0.0) return 0.0;
    return it->second / (1024.0 * 1024.0);
}

HardwareInfo read_hardware_info(const std::filesystem::path& path) {
    HardwareInfo info;
    const auto text = read_text_file(path);
    if (!text) return info;
    auto doc = JsonDoc::parse(*text);
    if (!doc) return info;
    JsonObject* root = doc->root_object();
    if (root == nullptr) return info;
    if (json_has(root, "dimm_count")) {
        JsonNode* node = json_object_get_member(root, "dimm_count");
        if (node != nullptr && JSON_NODE_HOLDS_VALUE(node)) {
            const GType type = json_node_get_value_type(node);
            if (type == G_TYPE_INT64 || type == G_TYPE_DOUBLE) {
                const int count = static_cast<int>(json_int(root, "dimm_count", 0));
                if (count >= 1 && count <= 16) info.dimm_count = count;
            }
        }
    }
    info.ram_total_gb = json_double(root, "ram_total_gb", 0.0);
    return info;
}

std::pair<int, std::string> read_dimm_count(const std::filesystem::path& hardware_path,
                                            const std::filesystem::path& meminfo_path) {
    const HardwareInfo info = read_hardware_info(hardware_path);
    if (info.dimm_count.has_value()) return {*info.dimm_count, "dmidecode"};
    const double total_gb = read_memory_total_gb(meminfo_path);
    return {total_gb > 96.0 ? 4 : 2, "auto"};
}

// ---------------------------------------------------------------- DiskModel
DiskModel::DiskModel(std::optional<std::filesystem::path> root) {
    root_ = root.has_value() ? *root : env_path_or("PC_POWER_SYS_BLOCK", "/sys/block");
    std::error_code ec;
    if (!std::filesystem::is_directory(root_, ec)) return;
    for (const auto& entry : std::filesystem::directory_iterator(root_, ec)) {
        if (!entry.is_directory(ec)) continue;
        const std::string name = entry.path().filename().string();
        if (name.rfind("nvme", 0) != 0 || name.size() < 3) continue;
        if (name.compare(name.size() - 2, 2, "n1") != 0) continue;
        if (!std::filesystem::is_regular_file(entry.path() / "stat", ec)) continue;
        devices_.push_back(name);
    }
    std::sort(devices_.begin(), devices_.end());
}

DiskModel::Reading DiskModel::read(double now_mono, const Estimates& est, bool reset) {
    if (reset) previous_.clear();
    Reading reading;
    reading.count = static_cast<int>(devices_.size());
    const double idle_w = std::max(0.0, est.nvme_idle_w);
    const double extra_w = std::max(0.0, est.nvme_active_extra_w);
    const double active_mbps = est.nvme_active_throughput_mbps;
    double total_w = 0.0;
    double total_mbps = 0.0;
    for (const auto& name : devices_) {
        const auto text = read_text_file(root_ / name / "stat");
        if (!text) continue;
        std::istringstream fields(*text);
        std::vector<std::string> tokens;
        std::string token;
        while (fields >> token) tokens.push_back(token);
        if (tokens.size() < 7) continue;
        long long read_sectors = 0;
        long long write_sectors = 0;
        try {
            read_sectors = std::stoll(tokens[2]);
            write_sectors = std::stoll(tokens[6]);
        } catch (...) {
            continue;
        }
        const long long sectors = read_sectors + write_sectors;
        const auto previous_it = previous_.find(name);
        const bool has_previous = previous_it != previous_.end();
        double mbps = 0.0;
        if (has_previous && now_mono > previous_it->second.second) {
            const long long delta = sectors - previous_it->second.first;
            if (delta > 0) {
                mbps = static_cast<double>(delta) * 512.0 /
                       (now_mono - previous_it->second.second) / 1e6;
            }
        }
        previous_[name] = {sectors, now_mono};
        const double ratio = active_mbps > 0.0 ? std::min(1.0, mbps / active_mbps) : 0.0;
        total_w += idle_w + extra_w * ratio;
        total_mbps += mbps;
    }
    reading.watts = total_w;
    reading.mbps = total_mbps;
    return reading;
}

// ---------------------------------------------------------------- NvidiaReader
NvidiaReader::NvidiaReader(bool enabled) {
    if (!enabled) return;
    if (const auto no_nvml = env_string("PC_POWER_NO_NVML"); no_nvml && *no_nvml == "1") return;
    lib_ = dlopen("libnvidia-ml.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (lib_ == nullptr) return;
    init_ = load_symbol<int (*)(void)>(lib_, "nvmlInit_v2");
    shutdown_ = load_symbol<int (*)(void)>(lib_, "nvmlShutdown");
    get_handle_ = load_symbol<int (*)(unsigned int, void**)>(lib_, "nvmlDeviceGetHandleByIndex_v2");
    get_power_ = load_symbol<int (*)(void*, unsigned int*)>(lib_, "nvmlDeviceGetPowerUsage");
    get_temp_ = load_symbol<int (*)(void*, unsigned int, unsigned int*)>(lib_, "nvmlDeviceGetTemperature");
    get_util_ = load_symbol<int (*)(void*, void*)>(lib_, "nvmlDeviceGetUtilizationRates");
    get_memory_ = load_symbol<int (*)(void*, void*)>(lib_, "nvmlDeviceGetMemoryInfo");
    get_name_ = load_symbol<int (*)(void*, char*, unsigned int)>(lib_, "nvmlDeviceGetName");
    if (init_ == nullptr || shutdown_ == nullptr || get_handle_ == nullptr || get_power_ == nullptr ||
        get_temp_ == nullptr || get_util_ == nullptr || get_memory_ == nullptr) {
        close();
        return;
    }
    if (init_() != 0) {
        shutdown_ = nullptr;
        dlclose(lib_);
        lib_ = nullptr;
        return;
    }
    void* device = nullptr;
    if (get_handle_(0, &device) != 0) {
        close();
        return;
    }
    device_ = device;
    if (get_name_ != nullptr) {
        std::array<char, 96> buffer{};
        if (get_name_(device_, buffer.data(), static_cast<unsigned int>(buffer.size())) == 0) {
            name_ = trim_copy(buffer.data());
        }
    }
}

NvidiaReader::~NvidiaReader() { close(); }

bool NvidiaReader::available() const { return lib_ != nullptr && device_ != nullptr; }

std::optional<GpuReading> NvidiaReader::read() {
    if (!available()) return std::nullopt;
    unsigned int power_mw = 0;
    if (get_power_(device_, &power_mw) != 0) return std::nullopt;
    const double power_w = static_cast<double>(power_mw) / 1000.0;
    if (!std::isfinite(power_w) || power_w < 0.0) return std::nullopt;
    GpuReading result;
    result.power_w = power_w;
    result.name = name_.empty() ? "NVIDIA GPU" : name_;
    unsigned int temp = 0;
    if (get_temp_(device_, 0, &temp) == 0) result.temp_c = static_cast<double>(temp);
    NvmlUtilization util{};
    if (get_util_(device_, &util) == 0) result.util_pct = static_cast<double>(util.gpu);
    NvmlMemory memory{};
    if (get_memory_(device_, &memory) == 0) {
        result.mem_used_mb = static_cast<double>(memory.used) / (1024.0 * 1024.0);
    }
    return result;
}

void NvidiaReader::close() {
    if (lib_ != nullptr) {
        if (shutdown_ != nullptr && device_ != nullptr) shutdown_();
        dlclose(lib_);
    }
    lib_ = nullptr;
    device_ = nullptr;
    init_ = nullptr;
    shutdown_ = nullptr;
    get_handle_ = nullptr;
    get_power_ = nullptr;
    get_temp_ = nullptr;
    get_util_ = nullptr;
    get_memory_ = nullptr;
    get_name_ = nullptr;
}

// ---------------------------------------------------------------- CpuUtil
CpuUtil::CpuUtil(std::filesystem::path stat_path) : path_(std::move(stat_path)) {}

double CpuUtil::read() {
    const auto text = read_text_file(path_);
    if (!text) return 0.0;
    std::istringstream input(*text);
    std::string line;
    if (!std::getline(input, line)) return 0.0;
    if (line.rfind("cpu ", 0) != 0) return 0.0;
    std::istringstream rest(line.substr(4));
    std::vector<unsigned long long> fields;
    unsigned long long value = 0;
    while (fields.size() < 8 && rest >> value) fields.push_back(value);
    if (fields.size() < 4) return 0.0;
    fields.resize(8, 0);
    const unsigned long long idle_all = fields[3] + fields[4];
    unsigned long long total = 0;
    for (const auto field : fields) total += field;
    double percent = 0.0;
    if (has_prev_ && total > prev_total_) {
        const unsigned long long delta_total = total - prev_total_;
        const unsigned long long delta_idle = idle_all - prev_idle_;
        const unsigned long long busy = delta_total > delta_idle ? delta_total - delta_idle : 0;
        percent = clamp_value(static_cast<double>(busy) / static_cast<double>(delta_total) * 100.0,
                              0.0, 100.0);
    }
    prev_total_ = total;
    prev_idle_ = idle_all;
    has_prev_ = true;
    return percent;
}

// ---------------------------------------------------------------- PowerSampler
PowerSampler::PowerSampler(const Config& config, bool use_nvml)
    : config_(normalize_config(config)), disks_(std::nullopt) {
    hwmon_root_ = env_path_or("PC_POWER_HWMON_DIR", "/sys/class/hwmon");
    powercap_root_ = env_path_or("PC_POWER_POWERCAP_DIR", "/sys/class/powercap");
    meminfo_path_ = env_path_or("PC_POWER_MEMINFO", "/proc/meminfo");
    hardware_file_ = hardware_json_path();
    rapl_file_ = rapl_json_path();
    const std::filesystem::path stat_path = env_path_or("PC_POWER_STAT_FILE", "/proc/stat");
    cpu_util_ = std::make_unique<CpuUtil>(stat_path);
    cpu_util_->read();  // ilk okumayı hazırla
    nvml_ = std::make_unique<NvidiaReader>(use_nvml);
}

PowerSampler::~PowerSampler() { close(); }

void PowerSampler::update_config(const Config& config) { config_ = normalize_config(config); }

void PowerSampler::close() {
    if (nvml_) nvml_->close();
}

Sample PowerSampler::read(double now_epoch, double now_mono) {
    const Estimates& est = config_.estimates;
    Sample sample;
    sample.ts = now_epoch;

    const double util_pct = clamp_value(cpu_util_->read(), 0.0, 100.0);
    const auto cpu_temp = read_cpu_temp(hwmon_root_);

    double cpu_w = 0.0;
    std::string cpu_detail;
    const auto rapl_w = read_rapl_package_w(now_epoch, rapl_file_);
    if (rapl_w.has_value()) {
        cpu_w = std::max(0.0, *rapl_w);
        sample.cpu_source = "measured";
        cpu_detail = "Intel RAPL · paket";
    } else {
        const auto pl1 = read_pl1_w(powercap_root_);
        cpu_w = estimate_cpu_w(util_pct, pl1, est);
        sample.cpu_source = "estimated";
        cpu_detail = str_printf("Tahmin · yük %%%d", static_cast<int>(std::llround(util_pct)));
    }
    sample.components.push_back(make_component("cpu", cpu_w, sample.cpu_source, cpu_detail));

    if (nvml_ && nvml_->available()) {
        const auto gpu = nvml_->read();
        if (gpu.has_value()) {
            sample.powers.gpu = std::max(0.0, gpu->power_w);
            sample.gpu_source = "measured";
            sample.gpu_temp_c = gpu->temp_c;
            sample.gpu_util_pct = gpu->util_pct;
            sample.gpu_name = gpu->name;
            std::string detail = "NVML";
            if (gpu->util_pct.has_value()) {
                detail += str_printf(" · yük %%%d", static_cast<int>(std::llround(*gpu->util_pct)));
            }
            sample.components.push_back(
                make_component("gpu", sample.powers.gpu, "measured", detail));
        }
    }

    const auto [dimm_count, dimm_source] = read_dimm_count(hardware_file_, meminfo_path_);
    const double mem_util = read_mem_util_pct(meminfo_path_);
    sample.dimm_count = dimm_count;
    sample.dimm_source = dimm_source;
    sample.mem_util_pct = mem_util;
    sample.powers.ram = ram_power_w(mem_util, dimm_count, est);
    sample.components.push_back(
        make_component("ram", sample.powers.ram, "estimated",
                       str_printf("%d×DIMM · %%%d kullanım", dimm_count,
                                  static_cast<int>(std::llround(mem_util)))));

    const DiskModel::Reading disk = disks_.read(now_mono, est);
    sample.nvme_count = disk.count;
    sample.nvme_mbps = disk.mbps;
    sample.powers.disk = disk.count > 0 ? disk.watts : 0.0;
    if (disk.count > 0) {
        sample.components.push_back(
            make_component("disk", sample.powers.disk, "estimated",
                           str_printf("%d NVMe · %s", disk.count, format_mbps(disk.mbps).c_str())));
    }

    sample.powers.board = board_power_w(cpu_w, est);
    sample.components.push_back(
        make_component("board", sample.powers.board, "estimated", "Anakart, VRM, fanlar"));

    sample.powers.cpu = cpu_w;
    sample.cpu_util_pct = util_pct;
    sample.cpu_temp_c = cpu_temp;
    sample.total_w = sample.powers.total();
    return sample;
}

}  // namespace pcpower
