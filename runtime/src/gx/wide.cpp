// SPDX-License-Identifier: MPL-2.0
#include "gx/wide.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "gx/corner.h"

namespace gx {
namespace {

constexpr double kNear = 6, kBeyond = 16;  // pixels from the edge of the screen: what ends there is made for it

struct Box {
    double x0, y0, x1, y1;
};

// Where a rectangle that lies level on the screen is. False: it is something else.
bool rectangle(const Corner (&c)[6], Box& box) {
    const auto [left, right] = std::minmax({c[0].x, c[1].x, c[2].x, c[3].x, c[4].x, c[5].x});
    const auto [top, bottom] = std::minmax({c[0].y, c[1].y, c[2].y, c[3].y, c[4].y, c[5].y});
    box = {left, top, right, bottom};
    for (const Corner& k : c)
        if (std::min(k.x - left, right - k.x) > 1 || std::min(k.y - top, bottom - k.y) > 1) return false;
    return right - left > 1 && bottom - top > 1;
}

Side middle(double size, double times) { return {float(1 / times), float(size / 2 * (1 - 1 / times))}; }

bool fills(double from, double to, double size, bool solid) {
    return from <= kNear && to >= size - kNear && (!solid || (from >= -kBeyond && to <= size + kBeyond));
}

// `solid`: it hides and is hidden, as things in a room. `plain`: it has no picture.
Side side(double from, double to, double size, double times, bool solid, bool plain) {
    const Side usual = middle(size, times);
    if (fills(from, to, size, solid)) return {};
    const bool low = from <= kNear, high = to >= size - kNear;
    if (solid || !plain || low == high || to < 0 || from > size) return usual;
    const float a = low ? float(from) : usual(float(from)), b = high ? float(to) : usual(float(to)), scale = (b - a) / float(to - from);
    return {scale, a - scale * float(from)};
}

float number(uint32_t word) { return std::bit_cast<float>(word); }

// The values of a row become `times` as far from the one that it has in the middle of the screen.
Row further(const Row& r, double middle, double times) {
    Row out;
    for (int i = 0; i < 4; ++i) out[i] = std::bit_cast<uint32_t>(float(number(r[i]) * times + (i == 3 ? middle * (1 - times) : 0)));
    return out;
}

// The same with a row for what the coordinates are divided by, and the other way round: a copy of the whole screen has its middle at 1/2.
Row closer(const Row& r, const Row& one, double times) {
    Row out;
    for (int i = 0; i < 4; ++i) out[i] = std::bit_cast<uint32_t>(float(number(r[i]) / times + number(one[i]) * 0.5 * (1 - 1 / times)));
    return out;
}

}  // namespace

Placement Wide::of(const Frame& f, const DrawCall& d, const Pipeline& p, const std::vector<uint32_t>& cached, const CopiedTextures& copied) const {
    Placement at{middle(kScreenWidth, x), middle(kScreenHeight, y), {}};
    const uint32_t used = f.textures[d.textures].used;
    const bool looks = copied.across && x != 1, looks_down = copied.down && y != 1;
    const auto look_up = [&] {
        if (!(looks || looks_down) || p.vertex_flags & Pipeline::kSecondMatrices || p.layout & part::kMatrices) return;
        for (uint32_t coord = 0; coord < p.coords; ++coord) {
            uint32_t slots = 0;
            for (uint32_t i = 0; i < p.stages; ++i)
                if (p.order[i] & 64 && (p.order[i] >> 3 & 7) == coord) slots |= 1u << (p.order[i] & 7);
            const bool across = slots & copied.across && at.x.times != 1, down = slots & copied.down && at.y.times != 1;
            if (!(across || down) || p.coord_source[coord] >> 4 & 7) continue;
            const uint32_t row = f.states[d.state].coord_rows[coord];
            const Row one = p.coord_source[coord] & 2 ? f.rows[row + 2] : Row{0, 0, 0, std::bit_cast<uint32_t>(1.0f)};
            at.coordinates.push_back({coord, {across ? closer(f.rows[row], one, x) : f.rows[row], down ? closer(f.rows[row + 1], one, y) : f.rows[row + 1]}});
        }
    };
    if (p.topology != Topology::Triangles || d.index_count != 6) return look_up(), at;
    const bool pictured = used && p.coords;
    // one coordinate, from a matrix with two rows and without another one
    const bool simple = p.coords == 1 && !(p.coord_source[0] >> 4 & 7) && !(p.coord_source[0] & 2) && !(p.vertex_flags & Pipeline::kSecondMatrices) && !(p.layout & part::kMatrices);
    Corner c[6];
    double w[6];
    bool level = simple;
    for (int i = 0; i < 6; ++i) {
        const uint32_t index = f.indices[d.first_index + i];
        if (!(level && corner(f, d, p, cached, index, 0, c[i], w[i])) && (level = false, !corner(f, d, p, cached, index, Object::kNone, c[i], w[i]))) return look_up(), at;
    }
    Box b;
    if (!rectangle(c, b)) return look_up(), at;
    const bool solid = p.depth & 1;
    at.x = side(b.x0, b.x1, kScreenWidth, x, solid, !pictured), at.y = side(b.y0, b.y1, kScreenHeight, y, solid, !pictured);

    const bool wider = x != 1 && fills(b.x0, b.x1, kScreenWidth, solid), taller = y != 1 && fills(b.y0, b.y1, kScreenHeight, solid);
    if (pictured && level && !copied.any && (wider || taller)) {
        // from the screen to the texture: the same everywhere, columns to columns and rows to rows
        const State& state = f.states[d.state];
        const double s_size = (state.coord_scale[0] & 0xFFFF) + 1.0, t_size = (state.coord_scale[1] & 0xFFFF) + 1.0;
        const auto left = std::min_element(c, c + 6, [](const Corner& a, const Corner& b) { return a.x + a.y < b.x + b.y; });
        const auto right = std::max_element(c, c + 6, [](const Corner& a, const Corner& b) { return a.x + a.y < b.x + b.y; });
        const double sx = (right->s - left->s) / (b.x1 - b.x0), ty = (right->t - left->t) / (b.y1 - b.y0);
        for (const Corner& k : c) level &= std::fabs(left->s + sx * (k.x - b.x0) - k.s) < 0.5 && std::fabs(left->t + ty * (k.y - b.y0) - k.t) < 0.5;
        uint32_t goes_on = 3;
        for (int i = 0; i < 8; ++i)
            if (used >> i & 1) goes_on &= (f.textures[d.textures].slot[i].mode0 & 3 ? 1 : 0) | (f.textures[d.textures].slot[i].mode0 >> 2 & 3 ? 2 : 0);
        if (p.blend & 1) goes_on = 3;  // over a scene the edges of the picture go on; alone they would be streaks
        if (level && (!wider || goes_on & 1) && (!taller || goes_on & 2)) {
            const uint32_t row = state.coord_rows[0];
            at.coordinates = {{0, {further(f.rows[row], (left->s + sx * (kScreenWidth / 2 - b.x0)) / s_size, wider ? x : 1),
                          further(f.rows[row + 1], (left->t + ty * (kScreenHeight / 2 - b.y0)) / t_size, taller ? y : 1)}}};
        }
    }
    if (copied.any) look_up();
    return at;
}

void Wide::part(float& from, float& to, float size, float times, bool both) {
    const bool low = from <= 0, high = to >= size;
    const auto moved = [&](float v) { return (v - size / 2) / times + size / 2; };
    if (!low || (both && !high)) from = moved(from);
    if (!high || (both && !low)) to = moved(to);
}

}  // namespace gx
