#pragma once

#include <cstdint>
#include <vector>

namespace pcpower {

struct IconPixmap {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> argb;  // SNI: ARGB32, ağ bayt sırası (A,R,G,B), premultiplied
};

IconPixmap make_bolt_argb(int size);
std::vector<IconPixmap> bolt_pixmaps(const std::vector<int>& sizes = {16, 22, 32});

}  // namespace pcpower
