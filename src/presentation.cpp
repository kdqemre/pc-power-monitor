#include "presentation.hpp"

#include "common.hpp"

namespace pcpower {

namespace {

std::string total_label(const std::string& prefix, const PeriodTotal* total, double fallback_tariff) {
    if (total == nullptr) return prefix + ": —";
    std::string text = prefix + ": " + format_kwh(total->kwh);
    const double tariff = total->tariff > 0.0 ? total->tariff : fallback_tariff;
    const auto cost = format_cost(total->kwh, tariff);
    if (cost.has_value()) text += " · " + *cost;
    return text;
}

MenuRow item_row(const std::string& key, const std::string& label, const std::string& action,
                 const std::string& icon = {}) {
    MenuRow row;
    row.separator = false;
    row.key = key;
    row.label = label;
    row.action = action;
    row.icon = icon;
    return row;
}

MenuRow separator_row(const std::string& key) {
    MenuRow row;
    row.separator = true;
    row.key = key;
    return row;
}

}  // namespace

std::vector<MenuRow> build_menu_rows(const State* state) {
    std::vector<MenuRow> rows;
    if (state == nullptr) {
        rows.push_back(item_row("header", "⚡ Anlık güç: veri bekleniyor…", kActionDetail));
    } else {
        rows.push_back(item_row(
            "header", "⚡ Anlık güç: " + format_watts(state->live.total_w), kActionDetail));
        for (const auto& component : state->live.components) {
            std::string label = component.name + ": " + format_watts(component.w) + " · " +
                                source_label(component.source);
            if (component.id == "cpu" && state->live.cpu_temp_c.has_value()) {
                label += " · " + format_number(*state->live.cpu_temp_c, 0) + "°C";
            } else if (component.id == "gpu" && state->live.gpu_temp_c.has_value()) {
                label += " · " + format_number(*state->live.gpu_temp_c, 0) + "°C";
            }
            rows.push_back(item_row(component.id, label, kActionDetail));
        }
    }

    rows.push_back(separator_row("sep1"));
    const double fallback_tariff = state != nullptr ? state->system.tariff : 0.0;
    const struct {
        const char* key;
        const char* prefix;
        const PeriodTotal* total;
    } total_rows[] = {
        {"today", "Bugün", state != nullptr ? &state->totals.today : nullptr},
        {"week", "Bu hafta", state != nullptr ? &state->totals.week : nullptr},
        {"month", "Bu ay", state != nullptr ? &state->totals.month : nullptr},
    };
    for (const auto& spec : total_rows) {
        rows.push_back(
            item_row(spec.key, total_label(spec.prefix, spec.total, fallback_tariff), kActionDetail));
    }

    rows.push_back(separator_row("sep2"));
    rows.push_back(item_row("detail", "Ayrıntılı İstatistikler…", kActionDetail,
                            "utilities-system-monitor-symbolic"));
    rows.push_back(item_row("settings", "Ayarlar…", kActionSettings, "emblem-system-symbolic"));
    rows.push_back(item_row("quit", "Çıkış", kActionQuit, "application-exit-symbolic"));
    return rows;
}

std::string build_topbar_label(const State* state, bool show_watts) {
    if (state == nullptr || !show_watts) return {};
    return " " + format_number(state->live.total_w, 0) + " W";
}

std::pair<std::string, std::string> build_tooltip(const State* state) {
    const std::string title = "PC Güç İzleme";
    if (state == nullptr) return {title, "Veri bekleniyor…"};
    return {title, "Anlık " + format_watts(state->live.total_w) + " · Bugün " +
                       format_kwh(state->totals.today.kwh)};
}

}  // namespace pcpower
