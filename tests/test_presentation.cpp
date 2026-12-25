#include "harness.hpp"
#include "presentation.hpp"

using namespace pcpower;

namespace {

Component comp(const std::string& id, const std::string& name, double w, const std::string& source,
               const std::string& detail = "") {
    return Component{id, name, w, source, detail, 0.0};
}

State make_state(double tariff = 2.5) {
    State s;
    s.live.total_w = 131.59;
    s.live.cpu_temp_c = 56.2;
    s.live.gpu_temp_c = 43.4;
    s.live.components = {
        comp("cpu", "İşlemci", 36.24, "measured"),
        comp("gpu", "Ekran kartı", 61.05, "measured"),
        comp("ram", "RAM", 5.6, "estimated"),
        comp("disk", "NVMe diskler", 3.1, "estimated"),
        comp("board", "Anakart + fan", 25.6, "estimated"),
    };
    s.totals.today = {"25 Aralık 2026, Cuma", 0.421, tariff > 0 ? std::optional<double>(1.0525) : std::nullopt,
                      0, 0, 0, 0, 0, tariff};
    s.totals.week = {"21–27 Ara 2026", 8.7, tariff > 0 ? std::optional<double>(21.75) : std::nullopt,
                     0, 0, 0, 0, 0, tariff};
    s.totals.month = {"Aralık 2026", 32.456, tariff > 0 ? std::optional<double>(81.14) : std::nullopt,
                      0, 0, 0, 0, 0, tariff};
    s.system.tariff = tariff;
    return s;
}

const MenuRow* find_row(const std::vector<MenuRow>& rows, const std::string& key) {
    for (const auto& row : rows) {
        if (row.key == key) return &row;
    }
    return nullptr;
}

}  // namespace

TEST(presentation_menu_rows_with_tariff) {
    const State state = make_state(2.5);
    const auto rows = build_menu_rows(&state);
    CHECK_EQ(rows.front().label, std::string("⚡ Anlık güç: 131,6 W"));
    const MenuRow* cpu = find_row(rows, "cpu");
    const MenuRow* gpu = find_row(rows, "gpu");
    const MenuRow* ram = find_row(rows, "ram");
    const MenuRow* disk = find_row(rows, "disk");
    const MenuRow* board = find_row(rows, "board");
    const MenuRow* today = find_row(rows, "today");
    const MenuRow* week = find_row(rows, "week");
    const MenuRow* month = find_row(rows, "month");
    const MenuRow* detail = find_row(rows, "detail");
    const MenuRow* settings = find_row(rows, "settings");
    const MenuRow* quit = find_row(rows, "quit");
    CHECK(cpu && gpu && ram && disk && board && today && week && month && detail && settings && quit);
    if (!cpu || !gpu || !today || !detail || !settings || !quit) return;
    CHECK_EQ(cpu->label, std::string("İşlemci: 36,2 W · ölçüm · 56°C"));
    CHECK_EQ(gpu->label, std::string("Ekran kartı: 61,1 W · ölçüm · 43°C"));
    CHECK_EQ(ram->label, std::string("RAM: 5,6 W · tahmin"));
    CHECK_EQ(disk->label, std::string("NVMe diskler: 3,1 W · tahmin"));
    CHECK_EQ(board->label, std::string("Anakart + fan: 25,6 W · tahmin"));
    CHECK_EQ(today->label, std::string("Bugün: 0,421 kWh · ≈ ₺1,05"));
    CHECK_EQ(week->label, std::string("Bu hafta: 8,700 kWh · ≈ ₺21,75"));
    CHECK_EQ(month->label, std::string("Bu ay: 32,456 kWh · ≈ ₺81,14"));
    CHECK_EQ(detail->action, std::string("detail"));
    CHECK_EQ(detail->icon, std::string("utilities-system-monitor-symbolic"));
    CHECK_EQ(settings->action, std::string("settings"));
    CHECK_EQ(quit->action, std::string("quit"));
    CHECK_EQ(cpu->action, std::string("detail"));
    int separators = 0;
    for (const auto& row : rows) {
        if (row.separator) ++separators;
    }
    CHECK_EQ(separators, 2);
    CHECK_EQ(rows[rows.size() - 3].key, std::string("detail"));
    CHECK_EQ(rows[rows.size() - 2].key, std::string("settings"));
    CHECK_EQ(rows[rows.size() - 1].key, std::string("quit"));
}

TEST(presentation_menu_without_tariff_hides_cost) {
    const State state = make_state(0.0);
    const auto rows = build_menu_rows(&state);
    CHECK_EQ(find_row(rows, "today")->label, std::string("Bugün: 0,421 kWh"));
    CHECK(find_row(rows, "week")->label.find("₺") == std::string::npos);
    CHECK(find_row(rows, "month")->label.find("₺") == std::string::npos);
}

TEST(presentation_menu_without_state) {
    const auto rows = build_menu_rows(nullptr);
    CHECK(rows.front().label.find("veri bekleniyor") != std::string::npos);
    CHECK_EQ(find_row(rows, "today")->label, std::string("Bugün: —"));
    CHECK_EQ(find_row(rows, "detail")->label, std::string("Ayrıntılı İstatistikler…"));
}

TEST(presentation_total_falls_back_to_system_tariff) {
    State state = make_state(2.5);
    state.totals.today.tariff = 0.0;
    const auto rows = build_menu_rows(&state);
    CHECK_EQ(find_row(rows, "today")->label, std::string("Bugün: 0,421 kWh · ≈ ₺1,05"));
}

TEST(presentation_topbar_label) {
    State state = make_state();
    CHECK_EQ(build_topbar_label(&state), std::string(" 132 W"));
    CHECK_EQ(build_topbar_label(&state, false), std::string(""));
    CHECK_EQ(build_topbar_label(nullptr), std::string(""));
    state.live.total_w = 1234.6;
    CHECK_EQ(build_topbar_label(&state), std::string(" 1.235 W"));
}

TEST(presentation_tooltip) {
    const State state = make_state();
    const auto tooltip = build_tooltip(&state);
    CHECK_EQ(tooltip.first, std::string("PC Güç İzleme"));
    CHECK_EQ(tooltip.second, std::string("Anlık 131,6 W · Bugün 0,421 kWh"));
    CHECK_EQ(build_tooltip(nullptr).second, std::string("Veri bekleniyor…"));
}
