#include "rapl_core.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <regex>
#include <sstream>
#include <thread>

#include <glib.h>
#include <sys/stat.h>

#include "common.hpp"

namespace pcpower {

namespace {

std::string trim_local(std::string value) {
    auto is_space = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    size_t begin = 0;
    while (begin < value.size() && is_space(static_cast<unsigned char>(value[begin]))) ++begin;
    size_t end = value.size();
    while (end > begin && is_space(static_cast<unsigned char>(value[end - 1]))) --end;
    return value.substr(begin, end - begin);
}

std::string fixed_number(double value, int decimals) {
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(decimals);
    out << value;
    return out.str();
}

void ensure_runtime_directory(const std::filesystem::path& runtime_dir) {
    std::error_code ec;
    std::filesystem::create_directories(runtime_dir, ec);
    ::chmod(runtime_dir.c_str(), 0755);
}

void write_hardware_file(const std::filesystem::path& runtime_dir) {
    const auto info = read_dmidecode_memory();
    if (!info.has_value()) return;
    const std::string json =
        "{\"dimm_count\":" + std::to_string(info->dimm_count) + ",\"ram_total_gb\":" +
        fixed_number(info->ram_total_gb, 1) + ",\"generated_at\":" + fixed_number(wall_time(), 6) +
        "}\n";
    write_text_atomic(runtime_dir / "hardware.json", json, 0644);
}

}  // namespace

std::string RaplPayload::to_json() const {
    std::ostringstream out;
    out << "{\"ts\":" << fixed_number(ts, 6) << ",\"available\":true,\"package_w\":"
        << fixed_number(package_w, 3) << ",\"domains\":{";
    bool first = true;
    for (const auto& [name, watts] : domains) {
        if (!first) out << ",";
        first = false;
        out << "\"" << name << "\":" << fixed_number(watts, 3);
    }
    out << "}";
    if (dram_w.has_value()) out << ",\"dram_w\":" << fixed_number(*dram_w, 3);
    if (psys_w.has_value()) out << ",\"psys_w\":" << fixed_number(*psys_w, 3);
    out << "}";
    return out.str();
}

std::map<std::string, RaplDomain> discover_rapl_domains(const std::filesystem::path& powercap_dir) {
    std::map<std::string, RaplDomain> domains;
    std::error_code ec;
    if (!std::filesystem::is_directory(powercap_dir, ec)) return domains;
    std::vector<std::filesystem::path> entries;
    for (const auto& entry : std::filesystem::directory_iterator(powercap_dir, ec)) {
        if (entry.is_directory(ec)) entries.push_back(entry.path());
    }
    std::sort(entries.begin(), entries.end());
    for (const auto& entry : entries) {
        const std::string base = entry.filename().string();
        if (base.rfind("intel-rapl:", 0) != 0) continue;
        const auto name_text = read_text_file(entry / "name");
        if (!name_text) continue;
        const std::string name = trim_local(*name_text);
        const std::filesystem::path energy = entry / "energy_uj";
        std::error_code file_ec;
        if (name.empty() || !std::filesystem::is_regular_file(energy, file_ec)) continue;
        uint64_t max_range = 0;
        if (const auto max_text = read_text_file(entry / "max_energy_range_uj")) {
            try {
                max_range = std::stoull(trim_local(*max_text));
            } catch (...) {
                max_range = 0;
            }
        }
        domains[entry.string()] = RaplDomain{name, energy, max_range};
    }
    return domains;
}

std::map<std::string, uint64_t> read_rapl_energies(const std::map<std::string, RaplDomain>& domains) {
    std::map<std::string, uint64_t> energies;
    for (const auto& [key, domain] : domains) {
        const auto text = read_text_file(domain.energy_path);
        if (!text) continue;
        try {
            energies[key] = std::stoull(trim_local(*text));
        } catch (...) {
        }
    }
    return energies;
}

std::map<std::string, double> compute_rapl_powers(
    const std::map<std::string, std::pair<uint64_t, uint64_t>>& previous,
    const std::map<std::string, uint64_t>& current, double dt_s) {
    std::map<std::string, double> powers;
    if (dt_s <= 0.0) return powers;
    for (const auto& [key, prev] : previous) {
        const auto current_it = current.find(key);
        if (current_it == current.end()) continue;
        const uint64_t before = prev.first;
        const uint64_t after = current_it->second;
        const uint64_t max_range = prev.second;
        uint64_t delta = 0;
        if (after >= before) {
            delta = after - before;
        } else if (max_range > 0) {
            delta = (max_range - before) + after;
        } else {
            continue;
        }
        powers[key] = static_cast<double>(delta) / 1e6 / dt_s;
    }
    return powers;
}

std::optional<RaplPayload> build_rapl_payload(const std::map<std::string, RaplDomain>& domains,
                                              const std::map<std::string, double>& powers,
                                              double ts) {
    std::map<std::string, double> by_name;
    for (const auto& [key, watts] : powers) {
        const auto domain_it = domains.find(key);
        if (domain_it == domains.end()) continue;
        by_name[domain_it->second.name] += std::max(0.0, watts);
    }
    double packages = 0.0;
    bool found_package = false;
    for (const auto& [name, watts] : by_name) {
        if (name.rfind("package-", 0) == 0) {
            packages += watts;
            found_package = true;
        }
    }
    if (!found_package) return std::nullopt;
    RaplPayload payload;
    payload.ts = ts;
    payload.package_w = std::round(packages * 1000.0) / 1000.0;
    for (const auto& [name, watts] : by_name) {
        payload.domains[name] = std::round(watts * 1000.0) / 1000.0;
    }
    if (by_name.count("dram")) payload.dram_w = std::round(by_name["dram"] * 1000.0) / 1000.0;
    if (by_name.count("psys")) payload.psys_w = std::round(by_name["psys"] * 1000.0) / 1000.0;
    return payload;
}

std::optional<DmidecodeMemory> parse_dmidecode_memory(const std::string& text) {
    static const std::regex pattern(R"(^\s*Size:\s+(\d+)\s+(MB|GB|TB)\b)");
    int count = 0;
    double total_gb = 0.0;
    std::istringstream input(text);
    std::string line;
    while (std::getline(input, line)) {
        std::smatch match;
        if (!std::regex_search(line, match, pattern)) continue;
        int amount = 0;
        try {
            amount = std::stoi(match[1].str());
        } catch (...) {
            continue;
        }
        if (amount <= 0) continue;
        const std::string unit = match[2].str();
        if (unit == "MB") {
            total_gb += amount / 1024.0;
        } else if (unit == "TB") {
            total_gb += amount * 1024.0;
        } else {
            total_gb += amount;
        }
        ++count;
    }
    if (count == 0) return std::nullopt;
    return DmidecodeMemory{count, std::round(total_gb * 10.0) / 10.0};
}

std::optional<DmidecodeMemory> read_dmidecode_memory() {
    gchar* standard_output = nullptr;
    gint wait_status = 0;
    GError* error = nullptr;
    const gchar* argv[] = {"dmidecode", "-t", "17", nullptr};
    const gboolean ok = g_spawn_sync(nullptr, const_cast<gchar**>(argv), nullptr,
                                     static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH),
                                     nullptr, nullptr, &standard_output, nullptr, &wait_status,
                                     &error);
    if (!ok) {
        if (error != nullptr) g_error_free(error);
        return std::nullopt;
    }
    const bool success = g_spawn_check_wait_status(wait_status, nullptr);
    std::optional<DmidecodeMemory> result;
    if (success && standard_output != nullptr) result = parse_dmidecode_memory(standard_output);
    g_free(standard_output);
    return result;
}

int run_rapl_once(const std::filesystem::path& powercap_dir,
                  const std::filesystem::path& runtime_dir, double interval,
                  bool skip_hardware) {
    ensure_runtime_directory(runtime_dir);
    const auto domains = discover_rapl_domains(powercap_dir);
    if (domains.empty()) {
        std::fprintf(stderr, "RAPL alanı bulunamadı\n");
        return 1;
    }
    if (!skip_hardware) {
        try {
            write_hardware_file(runtime_dir);
        } catch (const std::exception& exc) {
            std::fprintf(stderr, "hardware.json yazılamadı: %s\n", exc.what());
        }
    }
    const auto first = read_rapl_energies(domains);
    if (first.empty()) {
        std::fprintf(stderr, "RAPL enerji dosyaları okunamadı (izin?)\n");
        return 1;
    }
    const auto start = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::duration<double>(std::max(0.01, interval)));
    const auto second = read_rapl_energies(domains);
    const double dt_s =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::map<std::string, std::pair<uint64_t, uint64_t>> previous;
    for (const auto& [key, value] : first) previous[key] = {value, domains.at(key).max_range};
    const auto powers = compute_rapl_powers(previous, second, dt_s);
    const auto payload = build_rapl_payload(domains, powers, wall_time());
    if (!payload.has_value()) {
        std::fprintf(stderr, "Paket gücü hesaplanamadı\n");
        return 1;
    }
    const std::string json = payload->to_json();
    write_text_atomic(runtime_dir / "rapl.json", json + "\n", 0644);
    std::printf("%s\n", json.c_str());
    return 0;
}

int run_rapl_forever(const std::filesystem::path& powercap_dir,
                     const std::filesystem::path& runtime_dir, double interval,
                     bool skip_hardware) {
    ensure_runtime_directory(runtime_dir);
    auto domains = discover_rapl_domains(powercap_dir);
    if (domains.empty()) {
        std::fprintf(stderr, "RAPL alanı bulunamadı; 2 sn sonra yeniden denenecek\n");
    }
    double last_hardware = 0.0;
    if (!skip_hardware) {
        try {
            write_hardware_file(runtime_dir);
        } catch (const std::exception& exc) {
            std::fprintf(stderr, "hardware.json yazılamadı: %s\n", exc.what());
        }
        last_hardware = monotonic_time();
    }
    std::map<std::string, std::pair<uint64_t, uint64_t>> previous;
    double previous_time = 0.0;
    bool have_previous = false;
    double last_error_logged = 0.0;
    for (;;) {
        const auto tick_start = std::chrono::steady_clock::now();
        if (domains.empty()) domains = discover_rapl_domains(powercap_dir);
        const auto current = domains.empty() ? std::map<std::string, uint64_t>{}
                                             : read_rapl_energies(domains);
        const double now_mono = monotonic_time();
        if (!current.empty()) {
            if (have_previous) {
                const double dt_s = now_mono - previous_time;
                const auto powers = compute_rapl_powers(previous, current, dt_s);
                const auto payload = build_rapl_payload(domains, powers, wall_time());
                if (payload.has_value()) {
                    try {
                        write_text_atomic(runtime_dir / "rapl.json", payload->to_json() + "\n",
                                          0644);
                    } catch (const std::exception& exc) {
                        if (now_mono - last_error_logged > 60.0) {
                            std::fprintf(stderr, "rapl.json yazılamadı: %s\n", exc.what());
                            last_error_logged = now_mono;
                        }
                    }
                }
            }
            previous.clear();
            for (const auto& [key, value] : current) {
                previous[key] = {value, domains.at(key).max_range};
            }
            previous_time = now_mono;
            have_previous = true;
        } else if (now_mono - last_error_logged > 60.0) {
            std::fprintf(stderr, "RAPL enerji dosyaları okunamadı (izin?)\n");
            last_error_logged = now_mono;
        }
        if (!skip_hardware && now_mono - last_hardware >= 300.0) {
            try {
                write_hardware_file(runtime_dir);
            } catch (const std::exception& exc) {
                std::fprintf(stderr, "hardware.json yazılamadı: %s\n", exc.what());
            }
            last_hardware = now_mono;
        }
        const double elapsed =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - tick_start).count();
        std::this_thread::sleep_for(std::chrono::duration<double>(std::max(0.01, interval - elapsed)));
    }
    return 0;
}

int rapl_helper_main(int argc, char** argv) {
    std::filesystem::path powercap_dir = "/sys/class/powercap";
    std::filesystem::path runtime_dir = "/run/pc-power-monitor";
    double interval = 0.5;
    bool once = false;
    bool skip_hardware = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto need_value = [&](const char* name) -> std::optional<std::string> {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s için değer eksik\n", name);
                return std::nullopt;
            }
            return std::string(argv[++i]);
        };
        if (arg == "--once") {
            once = true;
        } else if (arg == "--skip-hardware") {
            skip_hardware = true;
        } else if (arg == "--powercap-dir") {
            auto value = need_value("--powercap-dir");
            if (!value) return 2;
            powercap_dir = *value;
        } else if (arg == "--runtime-dir") {
            auto value = need_value("--runtime-dir");
            if (!value) return 2;
            runtime_dir = *value;
        } else if (arg == "--interval") {
            auto value = need_value("--interval");
            if (!value) return 2;
            try {
                interval = std::stod(*value);
            } catch (...) {
                std::fprintf(stderr, "Geçersiz --interval: %s\n", value->c_str());
                return 2;
            }
        } else if (arg == "--help" || arg == "-h") {
            std::printf(
                "Kullanım: pc-power-rapl-helper [--powercap-dir DIR] [--runtime-dir DIR]\n"
                "                            [--interval SN] [--once] [--skip-hardware]\n");
            return 0;
        } else {
            std::fprintf(stderr, "Bilinmeyen seçenek: %s\n", arg.c_str());
            return 2;
        }
    }
    interval = std::max(0.05, interval);
    if (once) return run_rapl_once(powercap_dir, runtime_dir, interval, skip_hardware);
    return run_rapl_forever(powercap_dir, runtime_dir, interval, skip_hardware);
}

}  // namespace pcpower
