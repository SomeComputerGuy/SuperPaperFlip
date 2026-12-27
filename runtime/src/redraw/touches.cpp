#include <algorithm>

#include "pixels.h"

namespace redraw {
namespace {

struct Touch {
    uint64_t texture;
    int w, h;       // of the drawing
    struct Part {
        int x0, y0, x1, y1;
        int from_x, from_y;  // the texel that all of them become
    };
    std::vector<Part> parts;
};

const std::vector<Touch>& touches() {
    // a/p_kuppa- 97, 98, 99, Bowser's snout: the line under his eye goes on in another drawing. Its blunt end hung below that one,
    // and a corner of skin beside it covered a bit of it.
    static const std::vector<Touch::Part> snout = {{75, 33, 80, 34, 70, 34}, {79, 32, 82, 33, 77, 31}, {82, 30, 87, 32, 82, 28}};
    static const std::vector<Touch> all = {
        {0x151C216A3078F360, 104, 88, snout},
        {0x8C48698264D1A364, 104, 88, snout},
        {0x677CFCA9709D92E2, 104, 88, snout},
        {0xFBCF3F2C7CAC02A9, 88, 72, {{5, 19, 6, 20, 5, 17}}},  // 101, that other one: a hook at its end
    };
    return all;
}

}  // namespace

void touch_up(uint64_t texture, Drawing& d) {
    const auto t = std::ranges::find(touches(), texture, &Touch::texture);
    if (t == touches().end() || t->w != d.w || t->h != d.h) return;
    for (const Touch::Part& p : t->parts) {
        const uint32_t to = d.texels[size_t(p.from_y) * d.w + p.from_x];
        for (int y = p.y0; y < p.y1; y++) std::fill_n(&d.texels[size_t(y) * d.w + p.x0], p.x1 - p.x0, to);
    }
}

}  // namespace redraw
