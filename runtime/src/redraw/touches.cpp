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

bool too_fine_for_shapes(uint64_t texture) {
    // wicon.tpl 167 to 191: two sets of the counters' numbers, x, / and +
    static constexpr std::array<uint64_t, 25> all = {
        0xCE6A73A6A626F26A, 0x1D2F3E08AC1F2257, 0x7CA26F0E7555FCFB, 0xE9EB5BEA5D55F2AE, 0x03DACFFDAC7327A3, 0x6A36ACCFB22ACA72,
        0x9BD6AFA5512C390E, 0xEA8B730BF88B0FBA, 0x6D594621EF3F2615, 0x973D077FF0BFF5FB, 0x4B501107DFA67C7F, 0x2BBAB7192887001F,
        0xD1142DA81105DAA1, 0x8C1510B32874CB38, 0x6ABEAA59826BD958, 0x5F7A2F0E68915437, 0xC69B78C30E2B28A4, 0xABA51F43B9F35312,
        0x59A8551ED902215F, 0x9CC9163B4EAAC20C, 0x3B2C6D37FAEF33E6, 0x2C1BB79FEB9CCFA4, 0x703C7652AC62CB81, 0xAEC5E893D9A9AE4C,
        0x04C91CE73098C27E,
    };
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
