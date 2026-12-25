#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>

#include "sensors.hpp"

namespace pcpower {

struct RaplDomain {
    std::string name;
    std::filesystem::path energy_path;
    uint64_t max_range = 0;
};

std::map<std::string, RaplDomain> discover_rapl_domains(const std::filesystem::path& powercap_dir);
std::map<std::string, uint64_t> read_rapl_energies(const std::map<std::string, RaplDomain>& domains);
std::map<std::string, double> compute_rapl_powers(
    const std::map<std::string, std::pair<uint64_t, uint64_t>>& previous,
    const std::map<std::string, uint64_t>& current, double dt_s);

struct RaplPayload {
    double ts = 0.0;
    double package_w = 0.0;
    std::optional<double> dram_w;
    std::optional<double> psys_w;
    std::map<std::string, double> domains;
    std::string to_json() const;
};

std::optional<RaplPayload> build_rapl_payload(const std::map<std::string, RaplDomain>& domains,
                                              const std::map<std::string, double>& powers,
                                              double ts);

struct DmidecodeMemory {
    int dimm_count = 0;
    double ram_total_gb = 0.0;
};

std::optional<DmidecodeMemory> parse_dmidecode_memory(const std::string& text);
std::optional<DmidecodeMemory> read_dmidecode_memory();

int run_rapl_once(const std::filesystem::path& powercap_dir,
                  const std::filesystem::path& runtime_dir, double interval,
                  bool skip_hardware = false);
int run_rapl_forever(const std::filesystem::path& powercap_dir,
                     const std::filesystem::path& runtime_dir, double interval,
                     bool skip_hardware = false);
int rapl_helper_main(int argc, char** argv);

}  // namespace pcpower
