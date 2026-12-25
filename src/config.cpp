#include "config.hpp"

#include <cmath>
#include <memory>

#include "common.hpp"
#include "json_util.hpp"

namespace pcpower {

namespace {

double number_or(JsonObject* object, const char* key, double fallback) {
    if (object == nullptr || !json_object_has_member(object, key)) return fallback;
    JsonNode* node = json_object_get_member(object, key);
    if (node == nullptr || !JSON_NODE_HOLDS_VALUE(node)) return fallback;
    const GType type = json_node_get_value_type(node);
    if (type != G_TYPE_INT64 && type != G_TYPE_DOUBLE) return fallback;
    const double value = type == G_TYPE_INT64 ? static_cast<double>(json_node_get_int(node))
                                               : json_node_get_double(node);
    return std::isfinite(value) && value >= 0.0 ? value : fallback;
}

}  // namespace

Config default_config() { return Config{}; }

Config normalize_config(const Config& raw) {
    Config cfg = raw;
    const Config def{};
    if (!std::isfinite(cfg.tariff_try_per_kwh) || cfg.tariff_try_per_kwh < 0.0) {
        cfg.tariff_try_per_kwh = def.tariff_try_per_kwh;
    }
    auto clean = [](double value, double fallback) {
        return std::isfinite(value) && value >= 0.0 ? value : fallback;
    };
    cfg.estimates.cpu_idle_w = clean(cfg.estimates.cpu_idle_w, def.estimates.cpu_idle_w);
    cfg.estimates.cpu_default_pl1_w =
        clean(cfg.estimates.cpu_default_pl1_w, def.estimates.cpu_default_pl1_w);
    cfg.estimates.ram_idle_w_per_dimm =
        clean(cfg.estimates.ram_idle_w_per_dimm, def.estimates.ram_idle_w_per_dimm);
    cfg.estimates.ram_load_w_per_dimm =
        clean(cfg.estimates.ram_load_w_per_dimm, def.estimates.ram_load_w_per_dimm);
    cfg.estimates.nvme_idle_w = clean(cfg.estimates.nvme_idle_w, def.estimates.nvme_idle_w);
    cfg.estimates.nvme_active_extra_w =
        clean(cfg.estimates.nvme_active_extra_w, def.estimates.nvme_active_extra_w);
    cfg.estimates.nvme_active_throughput_mbps =
        clean(cfg.estimates.nvme_active_throughput_mbps,
              def.estimates.nvme_active_throughput_mbps);
    if (!(cfg.estimates.nvme_active_throughput_mbps > 0.0)) {
        cfg.estimates.nvme_active_throughput_mbps = def.estimates.nvme_active_throughput_mbps;
    }
    cfg.estimates.board_base_w = clean(cfg.estimates.board_base_w, def.estimates.board_base_w);
    cfg.estimates.fans_w = clean(cfg.estimates.fans_w, def.estimates.fans_w);
    cfg.estimates.vrm_loss_ratio = clean(cfg.estimates.vrm_loss_ratio, def.estimates.vrm_loss_ratio);
    return cfg;
}

Config normalize_config_object(JsonObject* object) {
    Config cfg;
    if (object == nullptr) return cfg;
    const Config def{};
    cfg.tariff_try_per_kwh = number_or(object, "tariff_try_per_kwh", def.tariff_try_per_kwh);
    if (json_has(object, "panel_show_watts")) {
        JsonNode* node = json_object_get_member(object, "panel_show_watts");
        if (node != nullptr && JSON_NODE_HOLDS_VALUE(node) &&
            json_node_get_value_type(node) == G_TYPE_BOOLEAN) {
            cfg.panel_show_watts = json_node_get_boolean(node);
        }
    }
    JsonObject* estimates = json_object(object, "estimates");
    if (estimates != nullptr) {
        cfg.estimates.cpu_idle_w =
            number_or(estimates, "cpu_idle_w", def.estimates.cpu_idle_w);
        cfg.estimates.cpu_default_pl1_w =
            number_or(estimates, "cpu_default_pl1_w", def.estimates.cpu_default_pl1_w);
        cfg.estimates.ram_idle_w_per_dimm =
            number_or(estimates, "ram_idle_w_per_dimm", def.estimates.ram_idle_w_per_dimm);
        cfg.estimates.ram_load_w_per_dimm =
            number_or(estimates, "ram_load_w_per_dimm", def.estimates.ram_load_w_per_dimm);
        cfg.estimates.nvme_idle_w =
            number_or(estimates, "nvme_idle_w", def.estimates.nvme_idle_w);
        cfg.estimates.nvme_active_extra_w =
            number_or(estimates, "nvme_active_extra_w", def.estimates.nvme_active_extra_w);
        cfg.estimates.nvme_active_throughput_mbps = number_or(
            estimates, "nvme_active_throughput_mbps", def.estimates.nvme_active_throughput_mbps);
        if (!(cfg.estimates.nvme_active_throughput_mbps > 0.0)) {
            cfg.estimates.nvme_active_throughput_mbps =
                def.estimates.nvme_active_throughput_mbps;
        }
        cfg.estimates.board_base_w =
            number_or(estimates, "board_base_w", def.estimates.board_base_w);
        cfg.estimates.fans_w = number_or(estimates, "fans_w", def.estimates.fans_w);
        cfg.estimates.vrm_loss_ratio =
            number_or(estimates, "vrm_loss_ratio", def.estimates.vrm_loss_ratio);
    }
    return normalize_config(cfg);
}

std::optional<Config> parse_config_json(const std::string& text) {
    std::string error;
    auto doc = JsonDoc::parse(text, &error);
    if (!doc) return std::nullopt;
    JsonObject* root = doc->root_object();
    if (root == nullptr) return std::nullopt;
    return normalize_config_object(root);
}

std::string config_to_json(const Config& config, bool pretty) {
    JsonBuilder* builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "tariff_try_per_kwh");
    json_builder_add_double_value(builder, config.tariff_try_per_kwh);
    json_builder_set_member_name(builder, "panel_show_watts");
    json_builder_add_boolean_value(builder, config.panel_show_watts);
    json_builder_set_member_name(builder, "estimates");
    json_builder_begin_object(builder);
    const auto& e = config.estimates;
    json_builder_set_member_name(builder, "cpu_idle_w");
    json_builder_add_double_value(builder, e.cpu_idle_w);
    json_builder_set_member_name(builder, "cpu_default_pl1_w");
    json_builder_add_double_value(builder, e.cpu_default_pl1_w);
    json_builder_set_member_name(builder, "ram_idle_w_per_dimm");
    json_builder_add_double_value(builder, e.ram_idle_w_per_dimm);
    json_builder_set_member_name(builder, "ram_load_w_per_dimm");
    json_builder_add_double_value(builder, e.ram_load_w_per_dimm);
    json_builder_set_member_name(builder, "nvme_idle_w");
    json_builder_add_double_value(builder, e.nvme_idle_w);
    json_builder_set_member_name(builder, "nvme_active_extra_w");
    json_builder_add_double_value(builder, e.nvme_active_extra_w);
    json_builder_set_member_name(builder, "nvme_active_throughput_mbps");
    json_builder_add_double_value(builder, e.nvme_active_throughput_mbps);
    json_builder_set_member_name(builder, "board_base_w");
    json_builder_add_double_value(builder, e.board_base_w);
    json_builder_set_member_name(builder, "fans_w");
    json_builder_add_double_value(builder, e.fans_w);
    json_builder_set_member_name(builder, "vrm_loss_ratio");
    json_builder_add_double_value(builder, e.vrm_loss_ratio);
    json_builder_end_object(builder);
    json_builder_end_object(builder);

    JsonNode* root = json_builder_get_root(builder);
    JsonGenerator* generator = json_generator_new();
    json_generator_set_root(generator, root);
    json_generator_set_pretty(generator, pretty);
    gchar* data = json_generator_to_data(generator, nullptr);
    std::string output = data != nullptr ? data : "";
    g_free(data);
    g_object_unref(generator);
    json_node_unref(root);
    g_object_unref(builder);
    if (pretty) output.push_back('\n');
    return output;
}

Config load_config(std::optional<std::filesystem::path> path, bool create) {
    const std::filesystem::path file = path.value_or(config_path());
    const auto text = read_text_file(file);
    if (!text) {
        const Config cfg = default_config();
        if (create) save_config(cfg, file);
        return cfg;
    }
    try {
        const auto parsed = parse_config_json(*text);
        if (parsed) return *parsed;
    } catch (...) {
    }
    return default_config();
}

Config save_config(const Config& config, std::optional<std::filesystem::path> path) {
    const std::filesystem::path file = path.value_or(config_path());
    const Config normalized = normalize_config(config);
    write_text_atomic(file, config_to_json(normalized, true), 0644);
    return normalized;
}

std::optional<double> config_mtime(std::optional<std::filesystem::path> path) {
    return file_mtime(path.value_or(config_path()));
}

}  // namespace pcpower
