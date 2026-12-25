#pragma once

#include <string>
#include <utility>
#include <vector>

#include "metrics.hpp"

namespace pcpower {

inline constexpr const char* kActionDetail = "detail";
inline constexpr const char* kActionSettings = "settings";
inline constexpr const char* kActionQuit = "quit";

struct MenuRow {
    bool separator = false;
    std::string key;
    std::string label;
    std::string action;
    std::string icon;
};

std::vector<MenuRow> build_menu_rows(const State* state);
std::string build_topbar_label(const State* state, bool show_watts = true);
std::pair<std::string, std::string> build_tooltip(const State* state);

}  // namespace pcpower
