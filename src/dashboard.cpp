#include "dashboard.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <adwaita.h>
#include <cairo.h>
#include <gdk/gdk.h>
#include <gtk/gtk.h>
#include <pango/pango.h>
#include <sys/stat.h>

#include "common.hpp"
#include "config.hpp"
#include "json_util.hpp"
#include "metrics.hpp"

namespace pcpower {

namespace {

constexpr const char* kCss = R"CSS(
window.pc-power-window { background-color: #0b1016; }
headerbar.pc-header {
    background-color: #0b1016;
    background-image: none;
    border-bottom: 1px solid #1a2532;
    box-shadow: none;
    min-height: 46px;
    padding: 0 8px;
}
.pc-root { background-color: #0b1016; }
.pc-card {
    background-color: #111923;
    border: 1px solid #1e2a38;
    border-radius: 16px;
    padding: 16px 18px;
}
.pc-hero {
    background-color: #0f1d2b;
    border-color: #20384d;
    padding: 16px 20px;
}
.pc-app-title { font-size: 15px; font-weight: 700; color: #edf3fa; }
.pc-eyebrow { font-size: 10px; font-weight: 700; color: #8ea0b5; }
.pc-hero-value { font-size: 54px; font-weight: 700; color: #f6f9fc; }
.pc-hero-unit { font-size: 22px; font-weight: 700; color: #93a7bd; }
.pc-card-value { font-size: 26px; font-weight: 700; color: #f3f7fb; }
.pc-small { font-size: 12px; color: #9aabbe; }
.pc-tiny { font-size: 10px; color: #73869c; }
.pc-muted { font-size: 12px; color: #8ea0b5; }
.pc-footer { font-size: 11px; color: #6f8196; }
.pc-pill { font-size: 10px; font-weight: 700; border-radius: 999px; padding: 3px 9px; }
.pc-pill-neutral { background-color: rgba(148, 163, 184, 0.14); color: #b9c7d8; }
.pc-pill-ok { background-color: rgba(52, 211, 153, 0.15); color: #43d9a3; }
.pc-pill-warn { background-color: rgba(251, 191, 36, 0.15); color: #f5c04a; }
.pc-pill-off { background-color: rgba(248, 113, 113, 0.15); color: #f88282; }
.pc-cost-on { font-size: 11px; font-weight: 700; color: #62c8f5; }
.pc-cost-off { font-size: 11px; color: #6f8196; }
.pc-comp-name { font-size: 13px; font-weight: 700; color: #e9f0f8; }
.pc-comp-detail { font-size: 10px; color: #7f91a6; }
.pc-comp-w { font-size: 13px; font-weight: 700; color: #e9f0f8; }
.pc-comp-pct { font-size: 11px; color: #8ea0b5; }
.pc-dot { border-radius: 999px; min-width: 9px; min-height: 9px; }
.pc-bg-cpu { background-color: #4da3ff; }
.pc-bg-gpu { background-color: #a78bfa; }
.pc-bg-ram { background-color: #34d399; }
.pc-bg-disk { background-color: #fbbf24; }
.pc-bg-board { background-color: #fb7185; }
.pc-bg-default { background-color: #94a3b8; }
.pc-settings-window { background-color: #0e1620; }
.pc-settings-body { background-color: #0e1620; }
headerbar.pc-settings-header {
    background-color: #0e1620;
    background-image: none;
    box-shadow: none;
    border-bottom: 1px solid #1a2532;
}
.pc-settings-title { font-size: 16px; font-weight: 700; color: #f1f5fa; }
button.pc-icon-button {
    background-color: transparent;
    background-image: none;
    border: 1px solid transparent;
    border-radius: 10px;
    min-width: 34px;
    min-height: 34px;
    padding: 0;
    color: #c3d0df;
}
button.pc-icon-button:hover { background-color: #16212d; }
)CSS";

constexpr double kPi = 3.14159265358979323846;

const char* component_hex(const std::string& id) {
    if (id == "cpu") return "#4da3ff";
    if (id == "gpu") return "#a78bfa";
    if (id == "ram") return "#34d399";
    if (id == "disk") return "#fbbf24";
    if (id == "board") return "#fb7185";
    return "#38bdf8";
}

const char* component_css(const std::string& id) {
    if (id == "cpu") return "pc-bg-cpu";
    if (id == "gpu") return "pc-bg-gpu";
    if (id == "ram") return "pc-bg-ram";
    if (id == "disk") return "pc-bg-disk";
    if (id == "board") return "pc-bg-board";
    return "pc-bg-default";
}

struct Rgba {
    double r, g, b, a;
};

Rgba hex_rgba(const char* hex, double alpha = 1.0) {
    unsigned int value = 0;
    if (hex != nullptr) {
        const char* digits = hex[0] == '#' ? hex + 1 : hex;
        std::sscanf(digits, "%6x", &value);
    }
    return {((value >> 16) & 0xFF) / 255.0, ((value >> 8) & 0xFF) / 255.0,
            (value & 0xFF) / 255.0, alpha};
}

void set_source_hex(cairo_t* cr, const char* hex, double alpha = 1.0) {
    const Rgba c = hex_rgba(hex, alpha);
    cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a);
}

void rounded_rect(cairo_t* cr, double x, double y, double width, double height, double radius) {
    radius = std::max(0.0, std::min({radius, std::fabs(width) / 2.0, std::fabs(height) / 2.0}));
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + width - radius, y + radius, radius, -kPi / 2.0, 0.0);
    cairo_arc(cr, x + width - radius, y + height - radius, radius, 0.0, kPi / 2.0);
    cairo_arc(cr, x + radius, y + height - radius, radius, kPi / 2.0, kPi);
    cairo_arc(cr, x + radius, y + radius, radius, kPi, 3.0 * kPi / 2.0);
    cairo_close_path(cr);
}

enum class TextAlign { Left, Center, Right };

void draw_text(cairo_t* cr, const std::string& text, double x, double y, double size,
               const char* color_hex, bool bold = false, TextAlign align = TextAlign::Left,
               double alpha = 1.0) {
    if (text.empty()) return;
    cairo_select_font_face(cr, "Noto Sans", CAIRO_FONT_SLANT_NORMAL,
                           bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, size);
    cairo_text_extents_t extents{};
    cairo_text_extents(cr, text.c_str(), &extents);
    if (align == TextAlign::Center) {
        x -= extents.x_advance / 2.0;
    } else if (align == TextAlign::Right) {
        x -= extents.x_advance;
    }
    set_source_hex(cr, color_hex, alpha);
    cairo_move_to(cr, x, y);
    cairo_show_text(cr, text.c_str());
}

double nice_ceiling(double value) {
    value = std::max(value, 1e-9);
    const double exponent = std::pow(10.0, std::floor(std::log10(value)));
    const double fraction = value / exponent;
    const double steps[] = {1.0, 1.2, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0};
    for (const double step : steps) {
        if (fraction <= step + 1e-9) return step * exponent;
    }
    return 10.0 * exponent;
}

int axis_decimals(double max_value) {
    if (max_value < 0.1) return 3;
    if (max_value < 10.0) return 2;
    return 0;
}

// ---------------------------------------------------------------- GTK yardımcıları
GtkWidget* make_box(GtkOrientation orientation, int spacing) {
    return gtk_box_new(orientation, spacing);
}

void set_margins(GtkWidget* widget, int top, int bottom, int start, int end) {
    gtk_widget_set_margin_top(widget, top);
    gtk_widget_set_margin_bottom(widget, bottom);
    gtk_widget_set_margin_start(widget, start);
    gtk_widget_set_margin_end(widget, end);
}

GtkWidget* make_label(const std::string& text, std::initializer_list<const char*> classes,
                      double xalign = 0.0, bool hexpand = false, bool wrap = false) {
    GtkWidget* label = gtk_label_new(text.c_str());
    for (const char* css : classes) gtk_widget_add_css_class(label, css);
    gtk_label_set_xalign(GTK_LABEL(label), static_cast<float>(xalign));
    gtk_widget_set_halign(label, xalign <= 0.25 ? GTK_ALIGN_START : GTK_ALIGN_END);
    gtk_widget_set_hexpand(label, hexpand ? TRUE : FALSE);
    if (wrap) {
        gtk_label_set_wrap(GTK_LABEL(label), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    }
    return label;
}

GtkWidget* make_picture(int width, int height, bool hexpand, bool vexpand) {
    GtkWidget* picture = gtk_picture_new();
    gtk_picture_set_can_shrink(GTK_PICTURE(picture), TRUE);
    gtk_picture_set_content_fit(GTK_PICTURE(picture), GTK_CONTENT_FIT_FILL);
    gtk_widget_set_size_request(picture, width > 0 ? width : -1, height > 0 ? height : -1);
    gtk_widget_set_hexpand(picture, hexpand ? TRUE : FALSE);
    gtk_widget_set_vexpand(picture, vexpand ? TRUE : FALSE);
    return picture;
}

// ---------------------------------------------------------------- pencere durumu
struct LegendRowWidgets {
    GtkWidget* grid = nullptr;
    GtkWidget* detail = nullptr;
    GtkWidget* watts = nullptr;
    GtkWidget* pct = nullptr;
};

struct StatCardWidgets {
    GtkWidget* card = nullptr;
    GtkWidget* period = nullptr;
    GtkWidget* value = nullptr;
    GtkWidget* cost = nullptr;
    GtkWidget* avg = nullptr;
    GtkWidget* peak = nullptr;
};

struct DashboardApp;

struct DashboardWindow {
    DashboardApp* app = nullptr;
    GtkWidget* window = nullptr;
    GtkWidget* status_pill = nullptr;

    GtkWidget* hero_value = nullptr;
    GtkWidget* hero_source_pill = nullptr;
    GtkWidget* temp_label = nullptr;
    GtkWidget* updated_label = nullptr;
    GtkWidget* mix_picture = nullptr;
    GtkWidget* mix_measured_label = nullptr;
    GtkWidget* mix_estimated_label = nullptr;
    StatCardWidgets today_card;
    StatCardWidgets week_card;
    StatCardWidgets month_card;

    GtkWidget* donut_picture = nullptr;
    GtkWidget* legend_box = nullptr;
    GtkWidget* hours_picture = nullptr;
    GtkWidget* days_picture = nullptr;
    GtkWidget* footer_label = nullptr;

    guint timer_id = 0;
    GtkWidget* settings_window = nullptr;
    GtkWidget* settings_spin = nullptr;

    gboolean has_signature = FALSE;
    gint64 sig_sec = 0;
    glong sig_nsec = 0;
    gint64 sig_size = -1;
    gboolean has_state = FALSE;
    State state;

    gboolean last_render_valid = FALSE;
    gint64 last_render_sec = 0;
    glong last_render_nsec = 0;
    gint64 last_render_size = -1;
    std::string last_render_kind;
    gboolean last_render_has_state = FALSE;

    std::vector<Component> donut_components;
    double donut_total = 0.0;
    double measured_w = 0.0;
    double estimated_w = 0.0;
    std::vector<HourBucket> hours_data;
    std::vector<DayBucket> days_data;
    std::vector<std::string> legend_ids;
    std::map<std::string, LegendRowWidgets> legend_rows;

    int last_mix_w = -1;
    int last_mix_h = -1;
    int last_donut_w = -1;
    int last_donut_h = -1;
    int last_hours_w = -1;
    int last_hours_h = -1;
    int last_days_w = -1;
    int last_days_h = -1;
};

struct DashboardApp {
    AdwApplication* app = nullptr;
    DashboardWindow* win = nullptr;
    gboolean pending_settings = FALSE;
    gboolean css_loaded = FALSE;
};

void render_charts(DashboardWindow* win);
void ensure_legend(DashboardWindow* win, const std::vector<Component>& components);
void refresh_window(DashboardWindow* win, gboolean force);
void open_settings(DashboardWindow* win);

// ---------------------------------------------------------------- Cairo çizimleri
using DrawFn = void (*)(cairo_t*, int, int, DashboardWindow*);

cairo_status_t png_write_cb(void* closure, const unsigned char* data, unsigned int length) {
    auto* buffer = static_cast<std::vector<unsigned char>*>(closure);
    buffer->insert(buffer->end(), data, data + length);
    return CAIRO_STATUS_SUCCESS;
}

GdkTexture* make_texture(DrawFn draw_fn, int width, int height, DashboardWindow* win) {
    width = std::max(1, width);
    height = std::max(1, height);
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    cairo_t* cr = cairo_create(surface);
    draw_fn(cr, width, height, win);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    std::vector<unsigned char> png;
    cairo_surface_write_to_png_stream(surface, png_write_cb, &png);
    cairo_surface_destroy(surface);
    GBytes* bytes = g_bytes_new(png.data(), png.size());
    GError* error = nullptr;
    GdkTexture* texture = gdk_texture_new_from_bytes(bytes, &error);
    g_bytes_unref(bytes);
    if (texture == nullptr) {
        if (error != nullptr) g_error_free(error);
        log_warn("Grafik texture üretilemedi");
    }
    return texture;
}

void set_picture_texture(GtkWidget* picture, GdkTexture* texture) {
    if (picture == nullptr || texture == nullptr) return;
    gtk_picture_set_paintable(GTK_PICTURE(picture), GDK_PAINTABLE(texture));
    g_object_unref(texture);
}

void draw_header_icon(cairo_t* cr, int width, int height, DashboardWindow*) {
    const double scale = std::min(width, height) / 22.0;
    cairo_save(cr);
    cairo_translate(cr, (width - 22.0 * scale) / 2.0, (height - 22.0 * scale) / 2.0);
    cairo_scale(cr, scale, scale);
    const double points[][2] = {{12.8, 1.0}, {4.0, 12.4}, {9.2, 12.4},
                                {7.0, 21.0}, {18.0, 8.6}, {12.4, 8.6}};
    cairo_move_to(cr, points[0][0], points[0][1]);
    for (size_t i = 1; i < sizeof(points) / sizeof(points[0]); ++i) {
        cairo_line_to(cr, points[i][0], points[i][1]);
    }
    cairo_close_path(cr);
    cairo_pattern_t* gradient = cairo_pattern_create_linear(0, 0, 0, 22);
    cairo_pattern_add_color_stop_rgb(gradient, 0.0, 1.0, 0.88, 0.38);
    cairo_pattern_add_color_stop_rgb(gradient, 1.0, 1.0, 0.64, 0.10);
    cairo_set_source(cr, gradient);
    cairo_fill(cr);
    cairo_pattern_destroy(gradient);
    cairo_restore(cr);
}

void draw_mix_bar(cairo_t* cr, int width, int height, DashboardWindow* win) {
    if (width <= 0 || height <= 0) return;
    rounded_rect(cr, 0, 0, width, height, height / 2.0);
    set_source_hex(cr, "#1b2838");
    cairo_fill(cr);
    const double total = win->measured_w + win->estimated_w;
    if (total <= 0.0) return;
    cairo_save(cr);
    rounded_rect(cr, 0, 0, width, height, height / 2.0);
    cairo_clip(cr);
    const double measured_width = width * (win->measured_w / total);
    set_source_hex(cr, "#38bdf8");
    cairo_rectangle(cr, 0, 0, measured_width, height);
    cairo_fill(cr);
    set_source_hex(cr, "#fbbf24");
    cairo_rectangle(cr, measured_width, 0, width - measured_width, height);
    cairo_fill(cr);
    cairo_restore(cr);
}

void draw_donut(cairo_t* cr, int width, int height, DashboardWindow* win) {
    const double cx = width / 2.0;
    const double cy = height / 2.0;
    const double radius = std::max(10.0, std::min(width, height) / 2.0 - 14.0);
    const double thickness = 22.0;
    cairo_set_line_width(cr, thickness);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    set_source_hex(cr, "#1b2838");
    cairo_arc(cr, cx, cy, radius, 0.0, 2.0 * kPi);
    cairo_stroke(cr);

    const double total = win->donut_total;
    if (total > 0.0 && !win->donut_components.empty()) {
        double angle = -kPi / 2.0;
        for (const auto& component : win->donut_components) {
            const double weight = std::max(0.0, component.w);
            if (weight <= 0.0) continue;
            const double sweep = (weight / total) * 2.0 * kPi;
            const double gap = std::min(0.035, sweep * 0.18);
            if (sweep > gap * 1.3) {
                set_source_hex(cr, component_hex(component.id));
                cairo_arc(cr, cx, cy, radius, angle + gap / 2.0, angle + sweep - gap / 2.0);
                cairo_stroke(cr);
            }
            angle += sweep;
        }
        draw_text(cr, format_number(total, 0) + " W", cx, cy + 3.0, 19.0, "#f2f6fb", true,
                  TextAlign::Center);
    } else {
        draw_text(cr, "—", cx, cy + 4.0, 22.0, "#93a5ba", true, TextAlign::Center);
    }
    draw_text(cr, "TOPLAM", cx, cy + 19.0, 8.5, "#6f8196", true, TextAlign::Center);
}

void draw_hours(cairo_t* cr, int width, int height, DashboardWindow* win) {
    const auto& data = win->hours_data;
    double max_value_raw = 0.0;
    for (const auto& item : data) max_value_raw = std::max(max_value_raw, std::max(0.0, item.avg_w));
    if (data.empty() || max_value_raw <= 0.0) {
        draw_text(cr, "Veri toplanıyor…", width / 2.0, height / 2.0 - 2.0, 13.0, "#93a5ba", true,
                  TextAlign::Center);
        draw_text(cr, "Saatlik ortalama güç ilk dakikalardan sonra oluşur", width / 2.0,
                  height / 2.0 + 16.0, 10.0, "#6f8196", false, TextAlign::Center);
        return;
    }
    const double left = 46.0, right = 10.0, top = 14.0, bottom = 24.0;
    const double plot_w = std::max(1.0, width - left - right);
    const double plot_h = std::max(1.0, height - top - bottom);
    const double max_value = nice_ceiling(max_value_raw * 1.12);
    for (const double fraction : {0.0, 0.5, 1.0}) {
        const double y = top + plot_h * (1.0 - fraction);
        set_source_hex(cr, "#1c2938");
        cairo_set_line_width(cr, 1.0);
        cairo_move_to(cr, left, y + 0.5);
        cairo_line_to(cr, left + plot_w, y + 0.5);
        cairo_stroke(cr);
        draw_text(cr, format_number(max_value * fraction, 0), left - 8.0, y + 3.5, 9.5, "#6f8196",
                  false, TextAlign::Right);
    }
    const int count = static_cast<int>(data.size());
    const double slot = plot_w / count;
    const double bar_width = std::min(18.0, std::max(3.0, slot * 0.55));
    for (int index = 0; index < count; ++index) {
        const double value = std::max(0.0, data[static_cast<size_t>(index)].avg_w);
        const double x = left + slot * index + (slot - bar_width) / 2.0;
        if (value > 0.0) {
            const double bar_height = std::max(1.5, (value / max_value) * plot_h);
            const double y = top + plot_h - bar_height;
            const bool current = data[static_cast<size_t>(index)].is_current;
            if (current) {
                set_source_hex(cr, "#67e8f9");
            } else {
                set_source_hex(cr, "#38bdf8", 0.86);
            }
            rounded_rect(cr, x, y, bar_width, bar_height, std::min(4.0, bar_width / 2.0));
            cairo_fill(cr);
        } else {
            set_source_hex(cr, "#253548");
            rounded_rect(cr, x, top + plot_h - 2.0, bar_width, 2.0, 1.0);
            cairo_fill(cr);
        }
        if (index % 3 == 0 || (index == count - 1 && (count - 1) % 3 >= 2)) {
            const std::string label = data[static_cast<size_t>(index)].label.substr(0, 2);
            draw_text(cr, label, left + slot * (index + 0.5), top + plot_h + 16.0, 9.5, "#6f8196",
                      false, TextAlign::Center);
        }
    }
}

void draw_days(cairo_t* cr, int width, int height, DashboardWindow* win) {
    const auto& data = win->days_data;
    double max_value_raw = 0.0;
    for (const auto& item : data) max_value_raw = std::max(max_value_raw, std::max(0.0, item.kwh));
    if (data.empty() || max_value_raw < 0.0005) {
        draw_text(cr, "Veri toplanıyor…", width / 2.0, height / 2.0 - 2.0, 13.0, "#93a5ba", true,
                  TextAlign::Center);
        draw_text(cr, "Günlük toplamlar biriktikçe grafik oluşur", width / 2.0, height / 2.0 + 16.0,
                  10.0, "#6f8196", false, TextAlign::Center);
        return;
    }
    const double left = 48.0, right = 10.0, top = 24.0, bottom = 38.0;
    const double plot_w = std::max(1.0, width - left - right);
    const double plot_h = std::max(1.0, height - top - bottom);
    const double max_value = nice_ceiling(max_value_raw * 1.18);
    const int decimals = axis_decimals(max_value);
    for (const double fraction : {0.0, 0.5, 1.0}) {
        const double y = top + plot_h * (1.0 - fraction);
        set_source_hex(cr, "#1c2938");
        cairo_set_line_width(cr, 1.0);
        cairo_move_to(cr, left, y + 0.5);
        cairo_line_to(cr, left + plot_w, y + 0.5);
        cairo_stroke(cr);
        draw_text(cr, format_number(max_value * fraction, decimals), left - 8.0, y + 3.5, 9.5,
                  "#6f8196", false, TextAlign::Right);
    }
    const int count = static_cast<int>(data.size());
    const double slot = plot_w / count;
    const double bar_width = std::min(38.0, std::max(8.0, slot * 0.5));
    for (int index = 0; index < count; ++index) {
        const auto& item = data[static_cast<size_t>(index)];
        const double value = std::max(0.0, item.kwh);
        const double x = left + slot * index + (slot - bar_width) / 2.0;
        const bool today = item.is_today;
        if (value > 0.0) {
            const double bar_height = std::max(2.0, (value / max_value) * plot_h);
            const double y = top + plot_h - bar_height;
            if (today) {
                set_source_hex(cr, "#34d399");
            } else {
                set_source_hex(cr, "#4b8ef7", 0.88);
            }
            rounded_rect(cr, x, y, bar_width, bar_height, std::min(4.0, bar_width / 2.0));
            cairo_fill(cr);
            if (value >= max_value * 0.035) {
                draw_text(cr, format_number(value, decimals), left + slot * (index + 0.5), y - 5.0,
                          9.0, "#93a5ba", false, TextAlign::Center);
            }
        }
        const double center_x = left + slot * (index + 0.5);
        draw_text(cr, item.label, center_x, top + plot_h + 16.0, 10.5,
                  today ? "#34d399" : "#93a5ba", today, TextAlign::Center);
        draw_text(cr, item.weekday, center_x, top + plot_h + 29.0, 9.0,
                  today ? "#34d399" : "#6f8196", false, TextAlign::Center);
    }
}

int widget_width(GtkWidget* widget, int fallback) {
    const int value = gtk_widget_get_width(widget);
    return value >= 8 ? value : fallback;
}

int widget_height(GtkWidget* widget, int fallback) {
    const int value = gtk_widget_get_height(widget);
    return value >= 4 ? value : fallback;
}

void render_charts(DashboardWindow* win) {
    const int mix_w = widget_width(win->mix_picture, 310);
    const int mix_h = widget_height(win->mix_picture, 8);
    const int donut_w = widget_width(win->donut_picture, 176);
    const int donut_h = widget_height(win->donut_picture, 176);
    const int hours_w = widget_width(win->hours_picture, 740);
    const int hours_h = widget_height(win->hours_picture, 200);
    const int days_w = widget_width(win->days_picture, 1100);
    const int days_h = widget_height(win->days_picture, 152);
    win->last_mix_w = mix_w;
    win->last_mix_h = mix_h;
    win->last_donut_w = donut_w;
    win->last_donut_h = donut_h;
    win->last_hours_w = hours_w;
    win->last_hours_h = hours_h;
    win->last_days_w = days_w;
    win->last_days_h = days_h;
    set_picture_texture(win->mix_picture, make_texture(draw_mix_bar, mix_w, mix_h, win));
    set_picture_texture(win->donut_picture, make_texture(draw_donut, donut_w, donut_h, win));
    set_picture_texture(win->hours_picture, make_texture(draw_hours, hours_w, hours_h, win));
    set_picture_texture(win->days_picture, make_texture(draw_days, days_w, days_h, win));
}

bool picture_sizes_changed(DashboardWindow* win) {
    return widget_width(win->mix_picture, 310) != win->last_mix_w ||
           widget_height(win->mix_picture, 8) != win->last_mix_h ||
           widget_width(win->donut_picture, 176) != win->last_donut_w ||
           widget_height(win->donut_picture, 176) != win->last_donut_h ||
           widget_width(win->hours_picture, 740) != win->last_hours_w ||
           widget_height(win->hours_picture, 200) != win->last_hours_h ||
           widget_width(win->days_picture, 1100) != win->last_days_w ||
           widget_height(win->days_picture, 152) != win->last_days_h;
}

// ---------------------------------------------------------------- lejant
std::string component_detail_markup(const Component& component) {
    std::string detail = component.detail;
    const std::string prefix = "Tahmin · ";
    if (detail.rfind(prefix, 0) == 0) detail = detail.substr(prefix.size());
    const bool measured = component.source == "measured";
    const char* badge = measured ? "ölçüm" : "tahmin";
    const char* color = measured ? "#5cc8f5" : "#f2bd45";
    std::string markup = std::string("<span foreground=\"") + color + "\" weight=\"bold\">" +
                         badge + "</span>";
    if (!detail.empty()) {
        gchar* escaped = g_markup_escape_text(detail.c_str(), -1);
        markup += " · <span foreground=\"#7f91a6\">" + std::string(escaped) + "</span>";
        g_free(escaped);
    }
    return markup;
}

void ensure_legend(DashboardWindow* win, const std::vector<Component>& components) {
    std::vector<std::string> ids;
    ids.reserve(components.size());
    for (const auto& component : components) ids.push_back(component.id);
    if (ids == win->legend_ids) return;
    win->legend_ids = ids;
    while (GtkWidget* child = gtk_widget_get_first_child(win->legend_box)) {
        gtk_box_remove(GTK_BOX(win->legend_box), child);
    }
    win->legend_rows.clear();
    if (components.empty()) {
        gtk_box_append(GTK_BOX(win->legend_box),
                       make_label("Veri bekleniyor…", {"pc-comp-detail"}));
        return;
    }
    for (const auto& component : components) {
        GtkWidget* grid = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
        gtk_grid_set_row_spacing(GTK_GRID(grid), 1);
        gtk_widget_set_hexpand(grid, TRUE);

        GtkWidget* dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(dot, "pc-dot");
        gtk_widget_add_css_class(dot, component_css(component.id));
        gtk_widget_set_size_request(dot, 9, 9);
        gtk_widget_set_halign(dot, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(dot, GTK_ALIGN_CENTER);

        GtkWidget* name = make_label(component.name, {"pc-comp-name"}, 0.0, true);
        GtkWidget* detail = make_label("", {"pc-comp-detail"}, 0.0, true);
        gtk_label_set_ellipsize(GTK_LABEL(detail), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(detail), 26);
        GtkWidget* watts = make_label("—", {"pc-comp-w"}, 1.0);
        gtk_widget_set_size_request(watts, 64, -1);
        gtk_widget_set_valign(watts, GTK_ALIGN_CENTER);
        GtkWidget* pct = make_label("—", {"pc-comp-pct"}, 1.0);
        gtk_widget_set_size_request(pct, 34, -1);
        gtk_widget_set_valign(pct, GTK_ALIGN_CENTER);

        gtk_grid_attach(GTK_GRID(grid), dot, 0, 0, 1, 2);
        gtk_grid_attach(GTK_GRID(grid), name, 1, 0, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), detail, 1, 1, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), watts, 2, 0, 1, 2);
        gtk_grid_attach(GTK_GRID(grid), pct, 3, 0, 1, 2);
        gtk_box_append(GTK_BOX(win->legend_box), grid);
        win->legend_rows[component.id] = {grid, detail, watts, pct};
    }
}

// ---------------------------------------------------------------- arayüz kurulumu
StatCardWidgets build_stat_card(const char* title) {
    StatCardWidgets card;
    card.card = make_box(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_add_css_class(card.card, "pc-card");
    gtk_widget_set_hexpand(card.card, TRUE);

    GtkWidget* top = make_box(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* title_label = make_label(title, {"pc-eyebrow"}, 0.0, true);
    card.period = make_label("—", {"pc-tiny"}, 1.0);
    gtk_box_append(GTK_BOX(top), title_label);
    gtk_box_append(GTK_BOX(top), card.period);
    gtk_box_append(GTK_BOX(card.card), top);

    GtkWidget* spacer_top = make_box(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_size_request(spacer_top, -1, 4);
    gtk_box_append(GTK_BOX(card.card), spacer_top);

    card.value = make_label("0,000 kWh", {"pc-card-value"});
    gtk_box_append(GTK_BOX(card.card), card.value);
    card.cost = make_label("Maliyet kapalı", {"pc-cost-off"});
    gtk_box_append(GTK_BOX(card.card), card.cost);

    GtkWidget* expander = make_box(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(expander, TRUE);
    gtk_box_append(GTK_BOX(card.card), expander);

    GtkWidget* stats = make_box(GTK_ORIENTATION_HORIZONTAL, 14);
    card.avg = make_label("Ort. —", {"pc-tiny"}, 0.0, true);
    card.peak = make_label("Zirve —", {"pc-tiny"}, 1.0);
    gtk_box_append(GTK_BOX(stats), card.avg);
    gtk_box_append(GTK_BOX(stats), card.peak);
    gtk_box_append(GTK_BOX(card.card), stats);
    return card;
}

GtkWidget* build_hero(DashboardWindow* win) {
    GtkWidget* card = make_box(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(card, "pc-card");
    gtk_widget_add_css_class(card, "pc-hero");
    gtk_widget_set_size_request(card, 352, -1);

    GtkWidget* top = make_box(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* eyebrow = make_label("ANLIK TÜKETİM", {"pc-eyebrow"}, 0.0, true);
    win->hero_source_pill = make_label("veri bekleniyor", {"pc-pill", "pc-pill-neutral"}, 0.5);
    gtk_box_append(GTK_BOX(top), eyebrow);
    gtk_box_append(GTK_BOX(top), win->hero_source_pill);
    gtk_box_append(GTK_BOX(card), top);

    GtkWidget* value_row = make_box(GTK_ORIENTATION_HORIZONTAL, 6);
    win->hero_value = make_label("—", {"pc-hero-value"});
    GtkWidget* unit = make_label("W", {"pc-hero-unit"});
    gtk_widget_set_valign(unit, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(unit, 11);
    gtk_box_append(GTK_BOX(value_row), win->hero_value);
    gtk_box_append(GTK_BOX(value_row), unit);
    gtk_box_append(GTK_BOX(card), value_row);

    GtkWidget* sub_row = make_box(GTK_ORIENTATION_HORIZONTAL, 12);
    win->temp_label = make_label("CPU — · GPU —", {"pc-small"}, 0.0, true);
    win->updated_label = make_label("—", {"pc-tiny"}, 1.0);
    gtk_box_append(GTK_BOX(sub_row), win->temp_label);
    gtk_box_append(GTK_BOX(sub_row), win->updated_label);
    gtk_box_append(GTK_BOX(card), sub_row);

    win->mix_picture = make_picture(0, 8, true, false);
    gtk_box_append(GTK_BOX(card), win->mix_picture);

    GtkWidget* legend = make_box(GTK_ORIENTATION_HORIZONTAL, 14);
    win->mix_measured_label = make_label("Ölçülen —", {"pc-tiny"}, 0.0, true);
    win->mix_estimated_label = make_label("Tahmini —", {"pc-tiny"}, 1.0);
    gtk_box_append(GTK_BOX(legend), win->mix_measured_label);
    gtk_box_append(GTK_BOX(legend), win->mix_estimated_label);
    gtk_box_append(GTK_BOX(card), legend);
    return card;
}

void on_settings_clicked(GtkButton*, gpointer data) {
    open_settings(static_cast<DashboardWindow*>(data));
}

void build_ui(DashboardWindow* win) {
    GtkWidget* header = adw_header_bar_new();
    gtk_widget_add_css_class(header, "pc-header");
    GtkWidget* title_box = make_box(GTK_ORIENTATION_HORIZONTAL, 8);

    GtkWidget* header_icon = gtk_picture_new();
    gtk_picture_set_can_shrink(GTK_PICTURE(header_icon), TRUE);
    gtk_picture_set_content_fit(GTK_PICTURE(header_icon), GTK_CONTENT_FIT_CONTAIN);
    gtk_widget_set_size_request(header_icon, 20, 20);
    gtk_widget_set_valign(header_icon, GTK_ALIGN_CENTER);
    set_picture_texture(header_icon, make_texture(draw_header_icon, 40, 40, win));
    GtkWidget* title = make_label("PC Güç İzleme", {"pc-app-title"});
    gtk_box_append(GTK_BOX(title_box), header_icon);
    gtk_box_append(GTK_BOX(title_box), title);
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), title_box);

    win->status_pill = make_label("● Bağlanıyor…", {"pc-pill", "pc-pill-neutral"}, 0.5);
    gtk_widget_set_valign(win->status_pill, GTK_ALIGN_CENTER);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), win->status_pill);
    GtkWidget* settings_button = gtk_button_new_from_icon_name("emblem-system-symbolic");
    gtk_widget_set_tooltip_text(settings_button, "Ayarlar (elektrik tarifesi)");
    gtk_widget_add_css_class(settings_button, "pc-icon-button");
    gtk_widget_set_valign(settings_button, GTK_ALIGN_CENTER);
    g_signal_connect(settings_button, "clicked", G_CALLBACK(on_settings_clicked), win);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), settings_button);

    GtkWidget* toolbar = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);

    GtkWidget* root = make_box(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_add_css_class(root, "pc-root");
    set_margins(root, 16, 12, 20, 20);

    // 1. satır: canlı tüketim + günlük/haftalık/aylık kartlar
    GtkWidget* row1 = make_box(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_box_append(GTK_BOX(row1), build_hero(win));
    win->today_card = build_stat_card("BUGÜN");
    win->week_card = build_stat_card("BU HAFTA");
    win->month_card = build_stat_card("BU AY");
    gtk_box_append(GTK_BOX(row1), win->today_card.card);
    gtk_box_append(GTK_BOX(row1), win->week_card.card);
    gtk_box_append(GTK_BOX(row1), win->month_card.card);
    gtk_box_append(GTK_BOX(root), row1);

    // 2. satır: bileşen dağılımı + son 24 saat
    GtkWidget* row2 = make_box(GTK_ORIENTATION_HORIZONTAL, 14);
    GtkWidget* components_card = make_box(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(components_card, "pc-card");
    gtk_widget_set_size_request(components_card, 446, -1);
    GtkWidget* comp_head = make_box(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_append(GTK_BOX(comp_head), make_label("BİLEŞEN DAĞILIMI", {"pc-eyebrow"}));
    gtk_box_append(GTK_BOX(comp_head),
                   make_label("Anlık güç · kaynak etiketli (ölçüm / tahmin)", {"pc-tiny"}));
    gtk_box_append(GTK_BOX(components_card), comp_head);
    GtkWidget* comp_body = make_box(GTK_ORIENTATION_HORIZONTAL, 14);
    win->donut_picture = make_picture(176, 176, false, false);
    gtk_widget_set_halign(win->donut_picture, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(win->donut_picture, GTK_ALIGN_CENTER);
    win->legend_box = make_box(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_hexpand(win->legend_box, TRUE);
    gtk_widget_set_valign(win->legend_box, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(comp_body), win->donut_picture);
    gtk_box_append(GTK_BOX(comp_body), win->legend_box);
    gtk_box_append(GTK_BOX(components_card), comp_body);
    gtk_box_append(GTK_BOX(row2), components_card);

    GtkWidget* hours_card = make_box(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(hours_card, "pc-card");
    gtk_widget_set_hexpand(hours_card, TRUE);
    GtkWidget* hours_head = make_box(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(hours_head), make_label("SON 24 SAAT", {"pc-eyebrow"}, 0.0, true));
    gtk_box_append(GTK_BOX(hours_head),
                   make_label("Saatlik ortalama güç (W)", {"pc-tiny"}, 1.0));
    gtk_box_append(GTK_BOX(hours_card), hours_head);
    win->hours_picture = make_picture(0, 200, true, true);
    gtk_box_append(GTK_BOX(hours_card), win->hours_picture);
    gtk_box_append(GTK_BOX(row2), hours_card);
    gtk_box_append(GTK_BOX(root), row2);

    // 3. satır: son 14 gün
    GtkWidget* days_card = make_box(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(days_card, "pc-card");
    GtkWidget* days_head = make_box(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(days_head), make_label("SON 14 GÜN", {"pc-eyebrow"}, 0.0, true));
    gtk_box_append(GTK_BOX(days_head),
                   make_label("Günlük enerji tüketimi (kWh)", {"pc-tiny"}, 1.0));
    gtk_box_append(GTK_BOX(days_card), days_head);
    win->days_picture = make_picture(0, 152, true, false);
    gtk_box_append(GTK_BOX(days_card), win->days_picture);
    gtk_box_append(GTK_BOX(root), days_card);

    win->footer_label = make_label("", {"pc-footer"}, 0.0, true, true);
    gtk_box_append(GTK_BOX(root), win->footer_label);

    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), root);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win->window), toolbar);

    ensure_legend(win, {});
    render_charts(win);
}

// ---------------------------------------------------------------- durum çizimi
void set_status(DashboardWindow* win, const std::string& kind, const std::string& text) {
    gtk_label_set_text(GTK_LABEL(win->status_pill), text.c_str());
    for (const char* css : {"pc-pill-ok", "pc-pill-warn", "pc-pill-off", "pc-pill-neutral"}) {
        gtk_widget_remove_css_class(win->status_pill, css);
    }
    const std::string css = "pc-pill-" + kind;
    gtk_widget_add_css_class(win->status_pill, css.c_str());
}

void render_cost_label(GtkWidget* label, const PeriodTotal& total, double tariff) {
    if (tariff > 0.0 && total.cost.has_value()) {
        const std::string text = "≈ " + format_try(*total.cost);
        gtk_label_set_text(GTK_LABEL(label), text.c_str());
        gtk_widget_remove_css_class(label, "pc-cost-off");
        gtk_widget_add_css_class(label, "pc-cost-on");
    } else {
        gtk_label_set_text(GTK_LABEL(label), "Maliyet kapalı (Ayarlar)");
        gtk_widget_remove_css_class(label, "pc-cost-on");
        gtk_widget_add_css_class(label, "pc-cost-off");
    }
}

void render_stat_card(StatCardWidgets& card, const PeriodTotal& total, double tariff) {
    gtk_label_set_text(GTK_LABEL(card.period), total.label.c_str());
    gtk_label_set_text(GTK_LABEL(card.value), format_kwh(total.kwh).c_str());
    render_cost_label(card.cost, total, tariff);
    gtk_label_set_text(GTK_LABEL(card.avg), ("Ort. " + format_watts(total.avg_w, 0)).c_str());
    gtk_label_set_text(GTK_LABEL(card.peak), ("Zirve " + format_watts(total.peak_w, 0)).c_str());
}

void render_state(DashboardWindow* win, const State& state) {
    const Live& live = state.live;
    const SystemInfo& system = state.system;

    gtk_label_set_text(GTK_LABEL(win->hero_value), format_number(live.total_w, 1).c_str());
    int measured_count = 0;
    for (const auto& component : live.components) {
        if (component.source == "measured") ++measured_count;
    }
    const int estimated_count = static_cast<int>(live.components.size()) - measured_count;
    const std::string pill = std::to_string(measured_count) + " ölçüm · " +
                             std::to_string(estimated_count) + " tahmin";
    gtk_label_set_text(GTK_LABEL(win->hero_source_pill), pill.c_str());

    const std::string cpu_text = live.cpu_temp_c.has_value()
                                     ? "CPU " + format_number(*live.cpu_temp_c, 0) + "°C"
                                     : "CPU —";
    const std::string gpu_text = live.gpu_temp_c.has_value()
                                     ? "GPU " + format_number(*live.gpu_temp_c, 0) + "°C"
                                     : "GPU —";
    gtk_label_set_text(GTK_LABEL(win->temp_label), (cpu_text + "  ·  " + gpu_text).c_str());
    gtk_label_set_text(GTK_LABEL(win->updated_label),
                       (local_hhmmss(live.timestamp) + " itibarıyla").c_str());

    const std::string measured_markup =
        "<span foreground=\"#5cc8f5\">●</span> Ölçülen " + format_watts(live.measured_w);
    const std::string estimated_markup =
        "<span foreground=\"#f2bd45\">●</span> Tahmini " + format_watts(live.estimated_w);
    gtk_label_set_markup(GTK_LABEL(win->mix_measured_label), measured_markup.c_str());
    gtk_label_set_markup(GTK_LABEL(win->mix_estimated_label), estimated_markup.c_str());
    win->measured_w = live.measured_w;
    win->estimated_w = live.estimated_w;

    render_stat_card(win->today_card, state.totals.today, system.tariff);
    render_stat_card(win->week_card, state.totals.week, system.tariff);
    render_stat_card(win->month_card, state.totals.month, system.tariff);

    ensure_legend(win, live.components);
    for (const auto& component : live.components) {
        const auto it = win->legend_rows.find(component.id);
        if (it == win->legend_rows.end()) continue;
        const std::string markup = component_detail_markup(component);
        gtk_label_set_markup(GTK_LABEL(it->second.detail), markup.c_str());
        gtk_label_set_text(GTK_LABEL(it->second.watts), format_watts(component.w).c_str());
        gtk_label_set_text(GTK_LABEL(it->second.pct),
                           (format_number(component.share * 100.0, 0) + "%").c_str());
    }
    win->donut_components = live.components;
    win->donut_total = live.total_w;
    win->hours_data = state.charts.hours;
    win->days_data = state.charts.days;

    std::string source_text;
    if (system.cpu_measured) {
        source_text = "Ölçüm: CPU (Intel RAPL), GPU (NVIDIA NVML)";
    } else {
        source_text = "Ölçüm: GPU (NVIDIA NVML) · CPU: tahmin (RAPL erişimi yok)";
    }
    const std::string ram_text =
        system.dimm_count > 0 ? "RAM (" + std::to_string(system.dimm_count) + "×DIMM)" : "RAM";
    const std::string footer = source_text + " · Tahmin: " + ram_text +
                               ", NVMe, anakart/VRM/fan · Toplam PC gücü; PSU kaybı, monitör ve "
                               "çevre birimleri hariç.";
    gtk_label_set_text(GTK_LABEL(win->footer_label), footer.c_str());
    render_charts(win);
}

void render_empty(DashboardWindow* win) {
    const PeriodBounds bounds = period_bounds(static_cast<int64_t>(wall_time()));
    gtk_label_set_text(GTK_LABEL(win->hero_value), "—");
    gtk_label_set_text(GTK_LABEL(win->hero_source_pill), "veri bekleniyor");
    gtk_label_set_text(GTK_LABEL(win->temp_label), "CPU —  ·  GPU —");
    gtk_label_set_text(GTK_LABEL(win->updated_label), "—");
    win->measured_w = 0.0;
    win->estimated_w = 0.0;
    gtk_label_set_markup(GTK_LABEL(win->mix_measured_label),
                         "<span foreground=\"#5cc8f5\">●</span> Ölçülen 0,0 W");
    gtk_label_set_markup(GTK_LABEL(win->mix_estimated_label),
                         "<span foreground=\"#f2bd45\">●</span> Tahmini 0,0 W");
    const PeriodTotal zero_today{"", 0.0, std::nullopt, 0.0, 0.0, 0.0, 0, 0, 0.0};
    PeriodTotal zero = zero_today;
    zero.label = bounds.today.label;
    render_stat_card(win->today_card, zero, 0.0);
    zero.label = bounds.week.label;
    render_stat_card(win->week_card, zero, 0.0);
    zero.label = bounds.month.label;
    render_stat_card(win->month_card, zero, 0.0);
    // Boş durumda kartlarda "Ort. —" / "Zirve —" görünsün.
    for (StatCardWidgets* card : {&win->today_card, &win->week_card, &win->month_card}) {
        gtk_label_set_text(GTK_LABEL(card->avg), "Ort. —");
        gtk_label_set_text(GTK_LABEL(card->peak), "Zirve —");
    }
    ensure_legend(win, {});
    win->donut_components.clear();
    win->donut_total = 0.0;
    win->hours_data.clear();
    win->days_data.clear();
    gtk_label_set_text(GTK_LABEL(win->footer_label),
                       "Servis çalışmıyor veya henüz veri yok. Başlatmak için terminalde: "
                       "pc-power start");
    render_charts(win);
}

void refresh_window(DashboardWindow* win, gboolean force) {
    gboolean have_state = FALSE;
    State current_state;
    gint64 sec = 0;
    glong nsec = 0;
    gint64 size = -1;
    struct stat sb {};
    const std::string path = state_path().string();
    if (::stat(path.c_str(), &sb) == 0) {
        sec = sb.st_mtim.tv_sec;
        nsec = sb.st_mtim.tv_nsec;
        size = sb.st_size;
        const bool same_signature = win->has_signature && win->sig_sec == sec &&
                                    win->sig_nsec == nsec && win->sig_size == size;
        if (!same_signature) {
            const auto text = read_text_file(state_path());
            bool parsed_ok = false;
            if (text) {
                auto parsed = state_from_json(*text);
                if (parsed) {
                    current_state = std::move(*parsed);
                    win->state = current_state;
                    win->has_state = TRUE;
                    have_state = TRUE;
                    parsed_ok = true;
                }
            }
            if (!parsed_ok) win->has_state = FALSE;
            win->has_signature = TRUE;
            win->sig_sec = sec;
            win->sig_nsec = nsec;
            win->sig_size = size;
        } else if (win->has_state) {
            current_state = win->state;
            have_state = TRUE;
        }
    } else {
        win->has_signature = FALSE;
        win->has_state = FALSE;
    }

    std::string kind;
    std::string status_text;
    if (!have_state) {
        kind = "off";
        status_text = "● Servis kapalı";
    } else {
        const double age = wall_time() - current_state.generated_at;
        if (age <= 3.5) {
            kind = "ok";
            status_text = "● Canlı";
        } else if (age <= 20.0) {
            kind = "warn";
            status_text = "● Gecikmeli";
        } else {
            kind = "off";
            status_text = "● Servis kapalı";
        }
    }
    set_status(win, kind, status_text);

    if (!force && win->last_render_valid && win->last_render_sec == sec &&
        win->last_render_nsec == nsec && win->last_render_size == size &&
        win->last_render_kind == kind && win->last_render_has_state == have_state) {
        return;
    }
    win->last_render_valid = TRUE;
    win->last_render_sec = sec;
    win->last_render_nsec = nsec;
    win->last_render_size = size;
    win->last_render_kind = kind;
    win->last_render_has_state = have_state;
    if (have_state) {
        render_state(win, current_state);
    } else {
        render_empty(win);
    }
}

gboolean on_timer(gpointer data) {
    auto* win = static_cast<DashboardWindow*>(data);
    refresh_window(win, FALSE);
    if (picture_sizes_changed(win)) render_charts(win);
    return G_SOURCE_CONTINUE;
}

// ---------------------------------------------------------------- ayarlar penceresi
gboolean on_settings_close_request(GtkWindow*, gpointer data) {
    auto* win = static_cast<DashboardWindow*>(data);
    win->settings_window = nullptr;
    win->settings_spin = nullptr;
    return FALSE;
}

void on_settings_cancel(GtkButton*, gpointer data) {
    auto* win = static_cast<DashboardWindow*>(data);
    if (win->settings_window != nullptr) gtk_window_close(GTK_WINDOW(win->settings_window));
}

void on_settings_save(GtkButton*, gpointer data) {
    auto* win = static_cast<DashboardWindow*>(data);
    if (win->settings_spin == nullptr) return;
    Config cfg = load_config();
    const double value = gtk_spin_button_get_value(GTK_SPIN_BUTTON(win->settings_spin));
    cfg.tariff_try_per_kwh = std::max(0.0, std::round(value * 10000.0) / 10000.0);
    save_config(cfg);
    if (win->settings_window != nullptr) gtk_window_close(GTK_WINDOW(win->settings_window));
}

void open_settings(DashboardWindow* win) {
    if (win->settings_window != nullptr) {
        gtk_window_present(GTK_WINDOW(win->settings_window));
        return;
    }
    GtkWidget* window = adw_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Ayarlar");
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(win->window));
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(window), 420, -1);
    gtk_widget_add_css_class(window, "pc-settings-window");
    g_signal_connect(window, "close-request", G_CALLBACK(on_settings_close_request), win);

    GtkWidget* toolbar = adw_toolbar_view_new();
    GtkWidget* header = adw_header_bar_new();
    gtk_widget_add_css_class(header, "pc-settings-header");
    GtkWidget* header_title = gtk_label_new("Ayarlar");
    gtk_widget_add_css_class(header_title, "pc-settings-title");
    gtk_widget_set_halign(header_title, GTK_ALIGN_CENTER);
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), header_title);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);

    GtkWidget* box = make_box(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(box, "pc-settings-body");
    set_margins(box, 20, 20, 20, 20);
    GtkWidget* title = make_label("Elektrik tarifesi", {"pc-settings-title"});
    GtkWidget* description = make_label(
        "1 kWh enerjinin TL karşılığı. 0 girilirse maliyet hesaplanmaz; kartlarda yalnızca kWh "
        "gösterilir.",
        {"pc-muted"}, 0.0, false, true);
    gtk_label_set_max_width_chars(GTK_LABEL(description), 40);

    GtkWidget* row = make_box(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* spin = gtk_spin_button_new_with_range(0.0, 100.0, 0.01);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(spin), 2);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(spin), TRUE);
    gtk_editable_set_width_chars(GTK_EDITABLE(spin), 8);
    const Config cfg = load_config();
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), cfg.tariff_try_per_kwh);
    gtk_widget_set_halign(spin, GTK_ALIGN_START);
    GtkWidget* suffix = make_label("₺ / kWh", {"pc-muted"});
    gtk_widget_set_valign(suffix, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(row), spin);
    gtk_box_append(GTK_BOX(row), suffix);

    GtkWidget* buttons = make_box(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    gtk_widget_set_margin_top(buttons, 4);
    GtkWidget* cancel = gtk_button_new_with_label("Vazgeç");
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_settings_cancel), win);
    GtkWidget* save = gtk_button_new_with_label("Kaydet");
    gtk_widget_add_css_class(save, "suggested-action");
    g_signal_connect(save, "clicked", G_CALLBACK(on_settings_save), win);
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(buttons), save);

    gtk_box_append(GTK_BOX(box), title);
    gtk_box_append(GTK_BOX(box), description);
    gtk_box_append(GTK_BOX(box), row);
    gtk_box_append(GTK_BOX(box), buttons);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), box);
    adw_window_set_content(ADW_WINDOW(window), toolbar);
    win->settings_window = window;
    win->settings_spin = spin;
    gtk_window_present(GTK_WINDOW(window));
}

// ---------------------------------------------------------------- uygulama yaşam döngüsü
gboolean on_main_close_request(GtkWindow*, gpointer data) {
    auto* app = static_cast<DashboardApp*>(data);
    DashboardWindow* win = app->win;
    if (win == nullptr) return FALSE;
    if (win->timer_id != 0) {
        g_source_remove(win->timer_id);
        win->timer_id = 0;
    }
    if (win->settings_window != nullptr) {
        gtk_window_destroy(GTK_WINDOW(win->settings_window));
        win->settings_window = nullptr;
        win->settings_spin = nullptr;
    }
    app->win = nullptr;
    return FALSE;
}

void on_main_destroy(GtkWidget*, gpointer data) {
    auto* win = static_cast<DashboardWindow*>(data);
    if (win->timer_id != 0) {
        g_source_remove(win->timer_id);
        win->timer_id = 0;
    }
    if (win->app != nullptr && win->app->win == win) win->app->win = nullptr;
    delete win;
}

gboolean on_settings_idle(gpointer data) {
    auto* app = static_cast<DashboardApp*>(data);
    if (app->win != nullptr) open_settings(app->win);
    return G_SOURCE_REMOVE;
}

void on_activate(GApplication* application, gpointer data) {
    auto* app = static_cast<DashboardApp*>(data);
    if (!app->css_loaded) {
        adw_style_manager_set_color_scheme(adw_style_manager_get_default(),
                                           ADW_COLOR_SCHEME_FORCE_DARK);
        GtkCssProvider* provider = gtk_css_provider_new();
        gtk_css_provider_load_from_string(provider, kCss);
        GdkDisplay* display = gdk_display_get_default();
        if (display != nullptr) {
            gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(provider),
                                                       GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        }
        g_object_unref(provider);
        app->css_loaded = TRUE;
    }
    if (app->win == nullptr) {
        auto* win = new DashboardWindow();
        win->app = app;
        win->window = adw_application_window_new(GTK_APPLICATION(application));
        gtk_window_set_title(GTK_WINDOW(win->window), "PC Güç İzleme");
        gtk_window_set_default_size(GTK_WINDOW(win->window), 1240, 860);
        gtk_widget_set_size_request(win->window, 1040, 700);
        gtk_widget_add_css_class(win->window, "pc-power-window");
        build_ui(win);
        g_signal_connect(win->window, "close-request", G_CALLBACK(on_main_close_request), app);
        g_signal_connect(win->window, "destroy", G_CALLBACK(on_main_destroy), win);
        app->win = win;
        refresh_window(win, TRUE);
        win->timer_id = g_timeout_add(1000, on_timer, win);
        gtk_window_present(GTK_WINDOW(win->window));
    } else {
        gtk_window_present(GTK_WINDOW(app->win->window));
    }
    if (app->pending_settings) {
        app->pending_settings = FALSE;
        g_idle_add(on_settings_idle, app);
    }
}

gint on_command_line(GApplication* application, GApplicationCommandLine* command_line,
                     gpointer data) {
    auto* app = static_cast<DashboardApp*>(data);
    GVariantDict* options = g_application_command_line_get_options_dict(command_line);
    if (options != nullptr && g_variant_dict_contains(options, "settings")) {
        app->pending_settings = TRUE;
    }
    int argc = 0;
    gchar** argv = g_application_command_line_get_arguments(command_line, &argc);
    for (int i = 0; i < argc; ++i) {
        if (argv[i] != nullptr && std::strcmp(argv[i], "--settings") == 0) {
            app->pending_settings = TRUE;
        }
    }
    g_strfreev(argv);
    g_application_activate(application);
    return 0;
}

}  // namespace

int run_dashboard(bool open_settings_flag) {
    DashboardApp dapp;
    dapp.app = adw_application_new("tr.local.PcPowerMonitor", G_APPLICATION_HANDLES_COMMAND_LINE);
    if (dapp.app == nullptr) return 1;
    g_application_add_main_option(G_APPLICATION(dapp.app), "settings", 0, G_OPTION_FLAG_NONE,
                                  G_OPTION_ARG_NONE, "Tarife ayarlarını aç", nullptr);
    g_signal_connect(dapp.app, "activate", G_CALLBACK(on_activate), &dapp);
    g_signal_connect(dapp.app, "command-line", G_CALLBACK(on_command_line), &dapp);
    std::string program = "pc-power";
    std::string settings_arg = "--settings";
    std::vector<gchar*> argv;
    argv.push_back(program.data());
    if (open_settings_flag) argv.push_back(settings_arg.data());
    argv.push_back(nullptr);
    const int status = g_application_run(G_APPLICATION(dapp.app),
                                         static_cast<int>(argv.size()) - 1, argv.data());
    g_object_unref(dapp.app);
    return status;
}

}  // namespace pcpower
