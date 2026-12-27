#include "emblems.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace redraw {
namespace {

constexpr Color kWhite{255, 255, 255}, kRed{221, 8, 0}, kGreen{49, 165, 57}, kLineM{58, 20, 16}, kLineL{26, 38, 16};

struct Layer {
    Color color;
    std::vector<int16_t> corners;  // x and y of each
};

}  // namespace

struct Emblem {
    uint64_t texture;
    int w, h;       // of the drawing
    bool plate;     // the first layer is all of the drawing
    int x0, y0, x1, y1;
    // What the texels of that part are, row by row, a number in front of a letter for as many of them. '.': nothing to do;
    // a: the colour of lines; b and c: that of the hat above and below the brim, spread from those with d and with e.
    const char* texels;
    Color line;
    std::vector<Layer> layers;
};

namespace {

const std::vector<Emblem>& emblems() {
    static const std::vector<Emblem> all = {
#include "emblems.inc"
    };
    return all;
}

}  // namespace

const Emblem* emblem_of(uint64_t texture, const Drawing& d) {
    const auto e = std::ranges::find(emblems(), texture, &Emblem::texture);
    return e != emblems().end() && e->w == d.w && e->h == d.h ? &*e : nullptr;
}

void take_off(const Emblem& e, Drawing& d) {
    struct Texel {
        int x, y;
        char what;
    };
    std::vector<Texel> texels;
    int at = 0;
    const int wide = e.x1 - e.x0;
    for (const char* c = e.texels; *c; c++) {
        int count = 0;
        for (; *c >= '0' && *c <= '9'; c++) count = 10 * count + *c - '0';
        for (count = std::max(count, 1); count; count--, at++)
            if (*c != '.') texels.push_back({e.x0 + at % wide, e.y0 + at / wide, *c});
    }
    const Drawing from = d;
    for (const Texel& t : texels) {
        Color color = e.line;
        if (t.what > 'c') continue;
        if (t.what != 'a') {
            float all = 0;
            Color sum{};
            for (const Texel& s : texels) {
                if (s.what != t.what + 2) continue;
                const float far = float((s.x - t.x) * (s.x - t.x) + (s.y - t.y) * (s.y - t.y)), weight = 1 / (far * far * far);
                for (int c = 0; c < 3; c++) sum[c] += float(from.texels[size_t(s.y) * d.w + s.x] >> 8 * c & 255) * weight;
                all += weight;
            }
            if (all) for (int c = 0; c < 3; c++) color[c] = sum[c] / all;
        }
        uint32_t& to = d.texels[size_t(t.y) * d.w + t.x];
        to = 0xFF000000;
        for (int c = 0; c < 3; c++) to |= uint32_t(color[c] + 0.5f) << 8 * c;
    }
}

void put_on(const Emblem& e, const Drawing& d, std::vector<Color>& large, std::vector<uint8_t>& alpha) {
    for (const Layer& l : e.layers) {
        std::vector<std::array<float, 2>> corners;
        for (size_t i = 0; i + 1 < l.corners.size(); i += 2) corners.push_back({float(l.corners[i]) / 64, float(l.corners[i + 1]) / 64});
        const std::vector<uint8_t> cover = filled(corners, d.w, d.h);
        for (size_t i = 0; i < cover.size(); i++)
            for (int c = 0; c < 3 && cover[i]; c++) large[i][c] += (l.color[c] - large[i][c]) * float(cover[i]) / 255;
        if (!e.plate || &l != &e.layers.front()) continue;
        alpha = cover;
        std::ranges::fill(large, l.color);
    }
}

}  // namespace redraw
