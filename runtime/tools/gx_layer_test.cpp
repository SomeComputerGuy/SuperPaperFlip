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
#include "gx/same_layers.h"
#include "gx/vertices.h"
#include "gx/wide.h"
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
        // half of them somewhere else, and some with other rows for the texture, as in a picture that shows more than the game's
        Placement placed;
        float times = 1, plus = 0;
        if (n % 2) placed.x = {from(0.7, 1), from(-20, 90)}, placed.y = {from(0.7, 1), from(-20, 70)};
        if (n % 4 == 3) {
            times = from(1, 1.4), plus = from(-0.5, 0.5);
            placed.coordinates = {{0, {Row{word(times), 0, 0, word(plus)}, Row{0, word(times), 0, word(plus)}}}};
        }
        if (!filled_parts(l.f, l.f.draws[0], l.p, {}, cells, 0, placed, inside, parts)) {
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
                    const float px = (x + at - placed.x.plus) / placed.x.times, py = (y + at - placed.y.plus) / placed.y.times;
                    if (px < l.x || py < l.y || px > l.x + l.w || py > l.y + l.h) continue;
                    const double s = ((l.s + (px - l.x) / l.w * l.across) * times + plus) * width, t = ((l.t + (py - l.y) / l.h * l.down) * times + plus) * height;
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

// Five draws at one place, each with its texture and its colour.
struct Pile {
    Frame f;
    std::vector<Pipeline> pipelines{simple(), simple()};

    Pile() {
        Layer l(0, 0, 608, 480, 0, 0, 13, 7.5, 64, 64, 1);
        l.f.textures[0].slot[0].mode0 |= 1 << 7;  // the same filter for smaller pictures
        f = l.f;
        pipelines[1].alpha_test = 0x3F;
        for (Pipeline& p : pipelines) p.colors = 1, p.order[0] = 1 << 6;
        for (uint32_t i = 1; i < 5; ++i) {
            f.vertices.insert(f.vertices.end(), l.f.vertices.begin(), l.f.vertices.end());
            f.objects.push_back({uint32_t(l.f.vertices.size()) * i, 5 * i, Object::kNone, 0});
            f.rows.insert(f.rows.end(), l.f.rows.begin(), l.f.rows.end());
            f.states.push_back(l.f.states[0]);
            f.states[i].coord_rows[0] += 5 * i;
            f.states[i].material[0] = i;
            f.textures.push_back(l.f.textures[0]);
            f.textures[i].slot[0].texture = i;
            f.draws.push_back({0, 6, i, 1, 0, i, 0, i, true});
        }
    }
    uint32_t count(uint32_t first = 0, uint32_t end = 5) const { return same_layers(f, pipelines, {}, first, end).count; }
    bool moved() const { return same_layers(f, pipelines, {}, 0, 5).moved; }
};

void joined() {
    const Pile good;
    CHECK(good.count() == 5);
    CHECK(good.count(2) == 3);
    CHECK(good.count(0, 3) == 3);  // a copy comes after it
    const TextureSet t = textures_of_layers(good.f, 1, 3);
    CHECK(t.used == 7 && t.slot[0].texture == 1 && t.slot[2].texture == 3);

    // what makes the third one different
    auto third = [](auto change) {
        Pile p;
        change(p);
        return p.count();
    };
    CHECK(third([](Pile& p) { p.f.rows[13][3] = word(1e-12f); }) == 5);
    CHECK(third([](Pile& p) { p.f.rows[13][3] = word(0.001f); }) == 5);
    CHECK(!good.moved());
    Pile drifts;
    drifts.f.rows[13][3] = word(1e-12f);
    CHECK(!drifts.moved());  // less than anybody can see
    drifts.f.rows[13][3] = word(0.001f);
    CHECK(drifts.moved());
    CHECK(third([](Pile& p) { p.f.rows[10][3] = word(1); }) == 2);
    CHECK(third([](Pile& p) { p.f.vertices[p.f.objects[2].vertices] = word(1); }) == 2);
    CHECK(third([](Pile& p) { p.f.states[2].alpha = 2; }) == 2);
    CHECK(third([](Pile& p) { p.f.states[2].tev_colors[1] = 1; }) == 2);
    CHECK(third([](Pile& p) { p.f.states[2].coord_scale[0] = 31; }) == 2);
    CHECK(third([](Pile& p) { p.f.textures[2].slot[0].mode0 |= 1 << 5; }) == 2);  // smaller levels
    CHECK(third([](Pile& p) { p.f.textures[2].used = 2; }) == 2);
    CHECK(third([](Pile& p) { p.f.draws[2].view = 1; }) == 2);
    CHECK(third([](Pile& p) { p.f.draws[2].pipeline = 1; }) == 2);
    CHECK(third([](Pile& p) { p.f.draws[2].index_count = 3; }) == 2);

    // no draw of this kind can be joined
    auto all = [](auto change) {
        Pile p;
        change(p.pipelines[0]);
        return p.count();
    };
    CHECK(all([](Pipeline& p) { p.blend = 1; }) == 1);
    CHECK(all([](Pipeline& p) { p.depth = 0x17; }) == 1);
    CHECK(all([](Pipeline& p) { p.alpha_test = 0x3F; }) == 1);
    CHECK(all([](Pipeline& p) { p.flags = Pipeline::kDestinationAlpha; }) == 1);
    CHECK(all([](Pipeline& p) { p.color_control[0] = 1; }) == 1);  // the colours of the corners
    CHECK(all([](Pipeline& p) { p.color_control[0] = 2; }) == 1);  // light
    CHECK(all([](Pipeline& p) { p.vertex_flags = Pipeline::kSecondMatrices; }) == 1);
    CHECK(all([](Pipeline& p) { p.indirect[0] = 1; }) == 1);
}

// gx/wide.h
constexpr float kMore = 1.25f;
void wide_view() {
    const auto near = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
    const auto placed = [&](const Layer& l, Wide wide = {kMore, 1}, CopiedTextures copied = {}) { return wide.of(l.f, l.f.draws[0], l.p, {}, copied); };
    const auto number = [](uint32_t v) { float f; std::memcpy(&f, &v, 4); return f; };
    // something in the scene moves closer to the middle, the other direction stays
    const Placement thing = placed(Layer(100, 50, 60, 70, 0, 0, 1, 1, 64, 64, 1));
    CHECK(near(thing.x(304), 304) && near(thing.x(0), 60.8f) && near(thing.x(608), 547.2f) && near(thing.y(17), 17) && thing.coordinates.empty());
    const Placement tall = placed(Layer(100, 50, 60, 70, 0, 0, 1, 1, 64, 64, 1), {1, kMore});
    CHECK(near(tall.y(240), 240) && near(tall.y(0), 48) && near(tall.x(17), 17));
    // a background goes from edge to edge; if its picture repeats, twice as far from the middle is the same place in it as before
    for (uint32_t wrap : {0u, 1u, 2u}) {
        const Layer back(0, 0, 608, 480, 0.5f, 0, 2, 1, 64, 64, wrap);
        const Placement at = placed(back);
        CHECK(near(at.x(0), 0) && near(at.x(608), 608) && at.coordinates.empty() == (wrap == 0));
        if (at.coordinates.empty()) continue;
        const auto s = [&](const Row& r, float x) { return number(r[0]) * (0.5f + 2 * x / 608) + number(r[3]); };
        for (float x : {0.0f, 100.0f, 304.0f, 608.0f}) CHECK(near(s(at.coordinates[0].rows[0], (x - 304) / kMore + 304), 0.5f + 2 * x / 608));
        CHECK(near(number(at.coordinates[0].rows[1][1]), 1) && near(number(at.coordinates[0].rows[1][3]), 0));
    }
    Layer dark(0, 0, 608, 480, 0, 0, 1, 1, 64, 64, 0);
    dark.p.blend = 1 | 5 << 5 | 4 << 8;
    CHECK(!placed(dark).coordinates.empty() && placed(dark, {kMore, 1}, {1, 1, 1}).coordinates.empty());
    // a pane that shows a copy of the screen: each of its pixels finds the same place in the picture as before
    const Layer pane(100, 50, 304, 240, 0.25f, 0.25f, 0.5f, 0.5f, 608, 480, 0);
    const Placement seen = placed(pane, {kMore, 1}, {1, 1, 1});
    CHECK(seen.coordinates.size() == 1 && near(number(seen.coordinates[0].rows[0][0]) * 0.25f + number(seen.coordinates[0].rows[0][3]), 0.3f) && near(number(seen.coordinates[0].rows[1][1]), 1));
    CHECK(placed(pane, {kMore, 1}, {1, 0, 1}).coordinates.empty());
    // a fade over a half keeps its edge, and ends where the scene has moved to
    Layer half(0, 0, 304, 480, 0, 0, 1, 1, 64, 64, 0);
    CHECK(near(placed(half).x(0), 60.8f));  // a picture is not stretched
    half.p.coords = 0, half.f.textures[0].used = 0;
    CHECK(near(placed(half).x(0), 0) && near(placed(half).x(304), 304));
    // a wall in the room is no background
    Layer wall(-200, 0, 1000, 480, 0, 0, 1, 1, 64, 64, 1);
    wall.p.depth = 0x17;
    CHECK(near(placed(wall).x(0), 60.8f) && placed(wall).coordinates.empty());
    // copies
    const auto part = [&](float from, float to, bool both) { Wide::part(from, to, 608, kMore, both); return std::pair(from, to); };
    CHECK(part(0, 608, true) == std::pair(0.0f, 608.0f) && near(part(0, 304, true).first, 60.8f) && part(0, 304, false).first == 0 && near(part(304, 456, false).second, 425.6f));
}

}  // namespace

void test_layers() {
    wide_view();
    joined();
    every_pixel();
    only_what_is_safe();
}
