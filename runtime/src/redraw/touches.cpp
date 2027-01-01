#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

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

std::vector<float> away_from(const std::vector<float>& part, int w, int h) {
    std::vector<std::array<float, 3>> rim;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const size_t i = size_t(y) * w + x;
            // (an edge can lie just between two places, too)
            const bool inside = (!x || part[i - 1] >= 1) && (x + 1 == w || part[i + 1] >= 1) && (!y || part[i - w] >= 1) && (y + 1 == h || part[i + w] >= 1);
            if (part[i] > 0 && !inside) rim.push_back({float(x), float(y), part[i]});
        }
    std::vector<float> away(part.size(), 1e9f);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float& to = away[size_t(y) * w + x];
            if (part[size_t(y) * w + x] >= 1) to = -0.5f;
            else
                for (const auto& [u, v, t] : rim) to = std::min(to, std::sqrt((float(x) - u) * (float(x) - u) + (float(y) - v) * (float(y) - v)) + 0.5f - t);
        }
    return away;
}

bool lies_on_ground(uint64_t texture) {
    // mouths with skin around them: a/p_wii_peach- 99, 100, 117, a/p_wii_luigi- 73
    static constexpr std::array<uint64_t, 4> all = {0x40994654B37D244F, 0x10508DA6D03329D8, 0x9F185AB0BC8BDED5, 0xAC84305979F47473};
    return std::ranges::find(all, texture) != all.end();
}

bool light_at_rim(uint64_t texture) {
    static constexpr std::array<uint64_t, 7> all = {
        0x19A494788B4E7F9E, 0x8BAA508EC5DD84D0, 0x1EB1083DE2AF4D1F,                      // wicon.tpl 103, a key with a gem, 91, a candle, 112, a mushroom
        0x9BF8875D32957ADE, 0xD8B48B35D8A628FC, 0x60C19A03E35A36D0, 0xAA52D7B40076F7D6,  // an eye, two parts of Bowser, one of a Koopa
    };
    return std::ranges::find(all, texture) != all.end();
}

bool loses_lines(uint64_t texture) {
    static constexpr std::array<uint64_t, 12> all = {
        0x4B27ED99C0E99FFE,  // map/mi3_01 16
        0x54495A0F96DC2632,  // map/he1_01 12
        0x75A6A9255FE215CA,  // map/mi3_06 14
        0x7B07EEB0EE6E8DDD,  // map/aa2_01 5
        0x82E5AFC97E93EED9,  // map/mac_30 1
        0xA6AF6FEA79DCA9E2,  // map/an2_08, a wall of bricks
        0xA9BAA9548E4E9457,  // map/aa2_01 2
        0xB9811584C6A92079,  // map/sp1_01 6
        0xC48F8D9BE1155806,  // a/e_dmen 53
        0xE09F6609D01D20FB,  // a/OFF_house_01 0
        0xEA37B99EBA8A3C02,  // map/aa2_01 1
        0xFCBE50D53F558807,  // map/aa2_01 4
    };
    return std::ranges::find(all, texture) != all.end();
}

bool loses_rim(uint64_t texture) {
    static constexpr std::array<uint64_t, 6> all = {
        0x59FE18AF02F36ECE,  // map/mac_09 18
        0x6B51F9001441E045,  // map/ta4_11 2
        0x75A6A9255FE215CA,  // map/mi3_06 14
        0xC48F8D9BE1155806,  // a/e_dmen 53
        0xDB1BD7E8576D71B8,  // map/kri_00 10
        0xDDA83AD3034132B9,  // a/e_nokoteki_j_2 12
    };
    return std::ranges::find(all, texture) != all.end();
}

Fine too_fine_for_shapes(uint64_t texture) {
    if (texture == 0xCDBA224115D77ECC || texture == 0xCC29AA3AFCD23EFE) return Fine::Other;  // wicon.tpl 330, a mask with a light on it, and 278, noodles
    // wicon.tpl 167 to 190: two sets of the counters' numbers, x and /
    static constexpr std::array<uint64_t, 24> all = {
        0xCE6A73A6A626F26A, 0x1D2F3E08AC1F2257, 0x7CA26F0E7555FCFB, 0xE9EB5BEA5D55F2AE, 0x03DACFFDAC7327A3, 0x6A36ACCFB22ACA72,
        0x9BD6AFA5512C390E, 0xEA8B730BF88B0FBA, 0x6D594621EF3F2615, 0x973D077FF0BFF5FB, 0x4B501107DFA67C7F, 0x2BBAB7192887001F,
        0xD1142DA81105DAA1, 0x8C1510B32874CB38, 0x6ABEAA59826BD958, 0x5F7A2F0E68915437, 0xC69B78C30E2B28A4, 0xABA51F43B9F35312,
        0x59A8551ED902215F, 0x9CC9163B4EAAC20C, 0x3B2C6D37FAEF33E6, 0x2C1BB79FEB9CCFA4, 0x703C7652AC62CB81, 0xAEC5E893D9A9AE4C,
    };
    const auto found = std::ranges::find(all, texture);
    return found == all.end() ? Fine::No : found < all.begin() + 4 ? Fine::Sign : Fine::Number;  // x and / come first
}

std::vector<uint8_t> part_in_two(const Drawing& d, const std::vector<uint8_t>& opaque, const std::vector<Color>& cleaned, std::vector<Color>& large, bool even_border) {
    constexpr float kLight = 0.52f;  // from here on it is the light one; more than half, as the dark gaps are thinner than a texel
    constexpr float kSame = 0.12f;   // as dark or as light as the utmost: the packing varies them a little
    auto sum = [](const Color& c) { return c[0] + c[1] + c[2]; };
    float least = 1e9f, most = -1;
    for (size_t i = 0; i < cleaned.size(); i++)
        if (d.texels[i] >> 31) least = std::min(least, sum(cleaned[i])), most = std::max(most, sum(cleaned[i]));
    const float same = kSame * (most - least);
    if (same < 1) return {};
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
    struct Border {
        float wide, x, y;  // x, y: how far it is moved
    };
    std::vector<float> part_light(large.size());  // how much of each place is light
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const float steep = std::hypot(at(part, x + 1, y) - at(part, x - 1, y), at(part, x, y + 1) - at(part, x, y - 1)) / 2;
            const float t = std::clamp(0.5f + (at(part, x, y) - kLight) / std::max(steep, 0.02f), 0.0f, 1.0f);
            for (int k = 0; k < 3; k++) large[size_t(y) * w + x][k] = dark[k] + (light[k] - dark[k]) * t;
            part_light[size_t(y) * w + x] = t;
        }
    if (!even_border) return {};
    const std::vector<float> away = away_from(part_light, w, h);
    auto edge_at = [&](int x, int y, const Border& b) {
        const float px = std::clamp(float(x) - b.x, 0.0f, float(w - 1)), py = std::clamp(float(y) - b.y, 0.0f, float(h - 1));
        const int x0 = std::min(int(px), w - 2), y0 = std::min(int(py), h - 2);
        const float r = px - float(x0), q = py - float(y0), *a = &away[size_t(y0) * w + x0];
        return std::clamp(0.5f + b.wide - ((a[0] * (1 - r) + a[1] * r) * (1 - q) + (a[w] * (1 - r) + a[w + 1] * r) * q), 0.0f, 1.0f);
    };
    // the border that is nearest to the disc's: some are wider on one side
    auto off = [&](const Border& b) {
        float all = 0;
        for (int y = 0; y < d.h; y++)
            for (int x = 0; x < d.w; x++) {
                float on = 0;
                for (int n = 0; n < 4; n++) on += edge_at(x * kTimes + 1 + n % 2, y * kTimes + 1 + n / 2, b) / 4;
                const float differs = on - float(opaque[size_t(y) * d.w + x]) / 255;
                all += differs * differs;
            }
        return all;
    };
    Border best{2 * kTimes, 0, 0};
    float least_off = off(best);
    for (float step = 2; step > 0.2f; step /= 2)
        for (bool better = true; better;) {
            better = false;
            for (const Border& to : {Border{step, 0, 0}, {-step, 0, 0}, {0, step, 0}, {0, -step, 0}, {0, 0, step}, {0, 0, -step}}) {
                const Border now{best.wide + to.wide, best.x + to.x, best.y + to.y};
                if (const float o = off(now); o < least_off) least_off = o, best = now, better = true;
            }
        }
    std::vector<uint8_t> edge(large.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) edge[size_t(y) * w + x] = uint8_t(edge_at(x, y, best) * 255 + 0.5f);
    return edge;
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
