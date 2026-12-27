#include <algorithm>
#include <array>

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

bool lies_on_ground(uint64_t texture) {
    // mouths with skin around them: a/p_wii_peach- 99, 100, 117, a/p_wii_luigi- 73
    static constexpr std::array<uint64_t, 4> all = {0x40994654B37D244F, 0x10508DA6D03329D8, 0x9F185AB0BC8BDED5, 0xAC84305979F47473};
    return std::ranges::find(all, texture) != all.end();
}

void touch_up(uint64_t texture, Drawing& d) {
    const auto t = std::ranges::find(touches(), texture, &Touch::texture);
    if (t == touches().end() || t->w != d.w || t->h != d.h) return;
    for (const Touch::Part& p : t->parts) {
        const uint32_t to = d.texels[size_t(p.from_y) * d.w + p.from_x];
        for (int y = p.y0; y < p.y1; y++) std::fill_n(&d.texels[size_t(y) * d.w + p.x0], p.x1 - p.x0, to);
    }
}

}  // namespace redraw
