#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include <json-glib/json-glib.h>

namespace pcpower {

struct Estimates {
    double cpu_idle_w = 10.0;
    double cpu_default_pl1_w = 100.0;
    double ram_idle_w_per_dimm = 2.2;
    double ram_load_w_per_dimm = 3.0;
    double nvme_idle_w = 1.5;
    double nvme_active_extra_w = 3.5;
    double nvme_active_throughput_mbps = 1000.0;
    double board_base_w = 14.0;
    double fans_w = 6.0;
    double vrm_loss_ratio = 0.10;
    bool operator==(const Estimates&) const = default;
};

struct Config {
    double tariff_try_per_kwh = 0.0;
    bool panel_show_watts = true;
    Estimates estimates;
    bool operator==(const Config&) const = default;
};

Config default_config();
Config normalize_config(const Config& raw);
Config normalize_config_object(JsonObject* object);
std::optional<Config> parse_config_json(const std::string& text);
std::string config_to_json(const Config& config, bool pretty = true);
Config load_config(std::optional<std::filesystem::path> path = std::nullopt, bool create = true);
Config save_config(const Config& config, std::optional<std::filesystem::path> path = std::nullopt);
std::optional<double> config_mtime(std::optional<std::filesystem::path> path = std::nullopt);

}  // namespace pcpower
