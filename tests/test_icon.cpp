#include "harness.hpp"
#include "icon.hpp"

using namespace pcpower;

TEST(icon_bolt_argb_layout_and_content) {
    for (int size : {16, 22, 32}) {
        const IconPixmap pixmap = make_bolt_argb(size);
        CHECK_EQ(pixmap.width, size);
        CHECK_EQ(pixmap.height, size);
        CHECK_EQ(pixmap.argb.size(), static_cast<size_t>(size * size * 4));
        std::vector<size_t> opaque_positions;
        for (size_t i = 0; i + 3 < pixmap.argb.size(); i += 4) {
            if (pixmap.argb[i] > 200) opaque_positions.push_back(i);
        }
        const int opaque = static_cast<int>(opaque_positions.size());
        const size_t middle_rgba = opaque_positions.empty() ? 0 : opaque_positions[opaque_positions.size() / 2];
        CHECK(opaque > static_cast<int>(size * size * 0.1));
        CHECK(opaque < static_cast<int>(size * size * 0.6));
        CHECK_EQ(static_cast<int>(pixmap.argb[0]), 0);
        CHECK(pixmap.argb[middle_rgba + 1] > 200);
        CHECK(pixmap.argb[middle_rgba + 2] > 80);
        CHECK(pixmap.argb[middle_rgba + 3] < 110);
    }
}

TEST(icon_bolt_pixmaps_default_sizes) {
    const auto pixmaps = bolt_pixmaps();
    CHECK_EQ(pixmaps.size(), size_t(3));
    if (pixmaps.size() != 3) return;
    CHECK_EQ(pixmaps[0].width, 16);
    CHECK_EQ(pixmaps[1].width, 22);
    CHECK_EQ(pixmaps[2].width, 32);
    for (const auto& pixmap : pixmaps) {
        CHECK_EQ(pixmap.argb.size(), static_cast<size_t>(pixmap.width * pixmap.height * 4));
    }
}
