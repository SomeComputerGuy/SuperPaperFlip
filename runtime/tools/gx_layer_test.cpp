// SPDX-License-Identifier: MPL-2.0
// Large layers that are mostly empty (gx/empty_cells.h): no pixel that shows something may be left out.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "gx/empty_cells.h"
#include "gx/vertices.h"
#include "gx_test.h"

namespace {

using namespace gx;

uint32_t word(float f) {
    uint32_t v;
    std::memcpy(&v, &f, 4);
    return v;
}

// one texture, its alpha is that of the pixel; what is 0 fails the test
Pipeline simple() {
    Pipeline p{};
    p.layout = part::kPosition | part::kCoord0;
    p.stages = 1, p.coords = 1;
    p.alpha_test = 0x46;  // more than the reference or equal, or less
    p.swap[1] = 0xC, p.swap[0] = 4;
    p.order[0] = 1 << 6 | 7 << 7;
    p.color_in[0] = 0x00F8FF | 8;
    p.alpha_in[0] = 7u << 13 | 7u << 10 | 7u << 7 | 4u << 4 | 1u << 19;
    p.coord_source[0] = 5 << 7;
    return p;
}

struct Layer {
    Frame f;
    Pipeline p = simple();
    float x, y, w, h;           // on the screen
    float s, t, across, down;   // in textures

    Layer(float x, float y, float w, float h, float s, float t, float across, float down, uint32_t width, uint32_t height, uint32_t wrap) : x(x), y(y), w(w), h(h), s(s), t(t), across(across), down(down) {
        for (int i = 0; i < 4; ++i) {
            const float right = i & 1, low = i >> 1;
            for (float v : {x + w * right, y + h * low, -1.0f, s + across * right, t + down * low}) f.vertices.push_back(word(v));
        }
        f.indices = {0, 1, 2, 2, 1, 3};
        f.objects.push_back({0, 0, Object::kNone, 0});
        f.rows = {{word(1), 0, 0, 0}, {0, word(1), 0, 0}, {0, 0, word(1), 0}, {word(1), 0, 0, 0}, {0, word(1), 0, 0}};
        State state{};
        state.coord_rows[0] = 3;
        state.coord_scale[0] = width - 1, state.coord_scale[1] = height - 1;
        state.alpha = 1;
        f.states.push_back(state);
        // pixels of the game as they are
        f.views.push_back({{word(1), word(1), 0, word(0), word(0), 0}, {word(1), 0, word(1), 0, 0, 0, 1}, {0, 0, 0}});
        TextureSet textures{};
        textures.used = 1;
        textures.slot[0].mode0 = wrap | wrap << 2 | 1 << 4;
        f.textures.push_back(textures);
        f.draws.push_back({0, 6, 0, 1, 0, 0, 0, 0, true});
    }
};

int wrapped(int v, int size, uint32_t wrap) {
    if (wrap == 0) return std::clamp(v, 0, size - 1);
    const int n = int(std::floor(double(v) / size));
    v -= n * size;
    return wrap == 2 && n & 1 ? size - 1 - v : v;
}

void every_pixel() {
    std::mt19937 random(5);
    auto from = [&](double a, double b) { return float(std::uniform_real_distribution<double>(a, b)(random)); };
    int cut = 0, drawn = 0;
    for (int n = 0; n < 400; ++n) {
        const uint32_t width = 8 * (8 + random() % 56), height = 8 * (8 + random() % 52), wrap = random() % 3;
        std::vector<uint32_t> texels(size_t(width) * height, 0x00FFFFFF);
        for (int i = int(random() % 6); i >= 0; --i) {
            const uint32_t x = random() % width, y = random() % height;
            for (uint32_t v = y; v < std::min(y + uint32_t(random() % 60) + 1, height); ++v)
                for (uint32_t u = x; u < std::min(x + 40u, width); ++u) texels[size_t(v) * width + u] = 0x01000000;
        }
        const EmptyCells cells = EmptyCells::of(texels.data(), width, height);
        const float turn = random() % 4 ? 1.0f : -1.0f;
        Layer l(from(-200, 200), from(-200, 200), from(100, 900), from(100, 700), from(-2, 2), from(-2, 2), turn * from(0.2, 2), from(0.2, 2), width, height, wrap);
        std::vector<ScreenPart> parts;
        const ScreenPart inside{int(random() % 100), int(random() % 100), 500 + int(random() % 140), 400 + int(random() % 128)};
        if (!filled_parts(l.f, l.f.draws[0], l.p, {}, cells, 0, inside, parts)) {
            ++drawn;
            continue;
        }
        ++cut;
        std::vector<uint8_t> shown(640 * 528);
        for (const ScreenPart& a : parts) {
            CHECK(a.x0 >= inside.x0 && a.y0 >= inside.y0 && a.x1 <= inside.x1 && a.y1 <= inside.y1 && a.x0 < a.x1 && a.y0 < a.y1);
            for (int y = a.y0; y < a.y1; ++y)
                for (int x = a.x0; x < a.x1; ++x) CHECK(!shown[size_t(y) * 640 + x]++);
        }
        for (int y = inside.y0; y < inside.y1; ++y) {
            for (int x = inside.x0; x < inside.x1; ++x) {
                if (shown[size_t(y) * 640 + x]) continue;
                // any place in the pixel, larger pictures have many
                for (float at : {0.02f, 0.98f}) {
                    const float px = x + at, py = y + at;
                    if (px < l.x || py < l.y || px > l.x + l.w || py > l.y + l.h) continue;
                    const double s = (l.s + (px - l.x) / l.w * l.across) * width, t = (l.t + (py - l.y) / l.h * l.down) * height;
                    for (double ds : {-0.5, 0.5})
                        for (double dt : {-0.5, 0.5})
                            CHECK(!(texels[size_t(wrapped(int(std::floor(t + dt)), int(height), wrap)) * width + wrapped(int(std::floor(s + ds)), int(width), wrap)] >> 24));
                }
            }
        }
    }
    if (cut < 100 || drawn < 10) std::printf("cut %d, drawn %d\n", cut, drawn);
    CHECK(cut >= 100 && drawn >= 10);
}

void only_what_is_safe() {
    State state{};
    state.alpha = 1;
    const Pipeline good = simple();
    CHECK(empty_is_invisible(good, state, 0));
    CHECK(!empty_is_invisible(good, state, 1));
    Pipeline p = good;
    p.alpha_test = 0x3F;  // everything passes, and is not blended
    CHECK(!empty_is_invisible(p, state, 0));
    p.blend = 1 | 5 << 5 | 4 << 8;
    CHECK(empty_is_invisible(p, state, 0));
    p.depth = 0x17;
    CHECK(!empty_is_invisible(p, state, 0));
    p.depth = 0, p.blend = 1 | 1 << 5 | 1 << 8;  // is added
    CHECK(!empty_is_invisible(p, state, 0));
    p = good, p.depth = 0x17;
    CHECK(empty_is_invisible(p, state, 0));
    p.pixel_format = 0x40;  // the depth is written before the pixel vanishes
    CHECK(!empty_is_invisible(p, state, 0));
    p = good, p.alpha_in[0] = 7u << 13 | 7u << 10 | 7u << 7 | 5u << 4 | 1u << 19;  // the alpha of the corners
    CHECK(!empty_is_invisible(p, state, 0));
    p = good, p.alpha_in[0] |= 1u << 16;  // plus a half
    CHECK(!empty_is_invisible(p, state, 0));
    p = good, p.swap[1] = 0;  // red becomes alpha
    CHECK(!empty_is_invisible(p, state, 0));
    p = good, p.alpha_in[0] = 7u << 13 | 4u << 10 | 5u << 7 | 7u << 4 | 1u << 19;  // times that of the corners
    CHECK(empty_is_invisible(p, state, 0));
}

}  // namespace

void test_layers() {
    every_pixel();
    only_what_is_safe();
}
