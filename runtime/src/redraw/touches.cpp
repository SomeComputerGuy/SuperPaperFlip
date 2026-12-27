#include <algorithm>
#include <cmath>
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
    // wicon.tpl 167 to 190: two sets of the counters' numbers, x and /
    static constexpr std::array<uint64_t, 24> all = {
        0xCE6A73A6A626F26A, 0x1D2F3E08AC1F2257, 0x7CA26F0E7555FCFB, 0xE9EB5BEA5D55F2AE, 0x03DACFFDAC7327A3, 0x6A36ACCFB22ACA72,
        0x9BD6AFA5512C390E, 0xEA8B730BF88B0FBA, 0x6D594621EF3F2615, 0x973D077FF0BFF5FB, 0x4B501107DFA67C7F, 0x2BBAB7192887001F,
        0xD1142DA81105DAA1, 0x8C1510B32874CB38, 0x6ABEAA59826BD958, 0x5F7A2F0E68915437, 0xC69B78C30E2B28A4, 0xABA51F43B9F35312,
        0x59A8551ED902215F, 0x9CC9163B4EAAC20C, 0x3B2C6D37FAEF33E6, 0x2C1BB79FEB9CCFA4, 0x703C7652AC62CB81, 0xAEC5E893D9A9AE4C,
    };
    return std::ranges::find(all, texture) != all.end();
}

void part_in_two(const Drawing& d, const std::vector<Color>& cleaned, std::vector<Color>& large) {
    constexpr float kLight = 0.52f;  // from here on it is the light one; more than half, as the dark gaps are thinner than a texel
    constexpr float kSame = 0.12f;   // as dark or as light as the utmost: the packing varies them a little
    auto sum = [](const Color& c) { return c[0] + c[1] + c[2]; };
    float least = 1e9f, most = -1;
    for (size_t i = 0; i < cleaned.size(); i++)
        if (d.texels[i] >> 31) least = std::min(least, sum(cleaned[i])), most = std::max(most, sum(cleaned[i]));
    const float same = kSame * (most - least);
    if (same < 1) return;
    auto mean = [&](float from, float to) {
        Color c{};
        float n = 0;
        for (size_t i = 0; i < cleaned.size(); i++) {
            if (!(d.texels[i] >> 31) || sum(cleaned[i]) < from || sum(cleaned[i]) > to) continue;
            n++;
            for (int k = 0; k < 3; k++) c[k] += (cleaned[i][k] - c[k]) / n;
        }
        return c;
    };
    const Color dark = mean(least, least + same), light = mean(most - same, most);
    least = sum(dark), most = sum(light);
    const int w = d.w * kTimes, h = d.h * kTimes;
    std::vector<float> part(large.size()), once(large.size());
    for (size_t i = 0; i < large.size(); i++) part[i] = (sum(large[i]) - least) / (most - least);
    // (evens out the steps of the network)
    auto at = [&](const std::vector<float>& of, int x, int y) { return of[size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; };
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) once[size_t(y) * w + x] = (at(part, x - 1, y) + 2 * at(part, x, y) + at(part, x + 1, y)) / 4;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) part[size_t(y) * w + x] = (at(once, x, y - 1) + 2 * at(once, x, y) + at(once, x, y + 1)) / 4;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const float steep = std::hypot(at(part, x + 1, y) - at(part, x - 1, y), at(part, x, y + 1) - at(part, x, y - 1)) / 2;
            const float t = std::clamp(0.5f + (at(part, x, y) - kLight) / std::max(steep, 0.02f), 0.0f, 1.0f);
            for (int k = 0; k < 3; k++) large[size_t(y) * w + x][k] = dark[k] + (light[k] - dark[k]) * t;
        }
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
