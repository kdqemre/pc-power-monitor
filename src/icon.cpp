#include "icon.hpp"

#include <cairo.h>

namespace pcpower {

namespace {

std::vector<uint8_t> argb_network_order(cairo_surface_t* surface) {
    cairo_surface_flush(surface);
    const int width = cairo_image_surface_get_width(surface);
    const int height = cairo_image_surface_get_height(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    unsigned char* data = cairo_image_surface_get_data(surface);
    std::vector<uint8_t> out(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    size_t pos = 0;
    for (int y = 0; y < height; ++y) {
        const unsigned char* row = data + y * stride;
        for (int x = 0; x < width; ++x) {
            const unsigned char blue = row[x * 4 + 0];
            const unsigned char green = row[x * 4 + 1];
            const unsigned char red = row[x * 4 + 2];
            const unsigned char alpha = row[x * 4 + 3];
            out[pos++] = alpha;
            out[pos++] = red;
            out[pos++] = green;
            out[pos++] = blue;
        }
    }
    return out;
}

}  // namespace

IconPixmap make_bolt_argb(int size) {
    IconPixmap pixmap;
    pixmap.width = size;
    pixmap.height = size;
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return pixmap;
    }
    cairo_t* cr = cairo_create(surface);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_BEST);
    cairo_scale(cr, static_cast<double>(size) / 22.0, static_cast<double>(size) / 22.0);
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
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(gradient);
    cairo_set_source_rgba(cr, 0.12, 0.08, 0.0, 0.55);
    cairo_set_line_width(cr, 0.9);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_stroke(cr);
    cairo_destroy(cr);
    pixmap.argb = argb_network_order(surface);
    cairo_surface_destroy(surface);
    return pixmap;
}

std::vector<IconPixmap> bolt_pixmaps(const std::vector<int>& sizes) {
    std::vector<IconPixmap> result;
    result.reserve(sizes.size());
    for (int size : sizes) result.push_back(make_bolt_argb(size));
    return result;
}

}  // namespace pcpower
