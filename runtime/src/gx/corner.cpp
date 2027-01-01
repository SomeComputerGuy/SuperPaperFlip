// SPDX-License-Identifier: MPL-2.0
#include "gx/corner.h"

#include <cmath>
#include <cstring>

#include "gx/vertices.h"

namespace gx {
namespace {

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }

float number(uint32_t word) {
    float f;
    std::memcpy(&f, &word, 4);
    return f;
}

}  // namespace

bool corner(const Frame& f, const DrawCall& d, const Pipeline& p, const std::vector<uint32_t>& cached, uint32_t index, uint32_t coord, Corner& out, double& depth, const Row* rows_instead) {
    const Object& o = f.objects[d.first_object + (index >> 16)];
    const uint32_t* v = (d.vertices_in_frame ? f.vertices.data() : cached.data()) + o.vertices + (index & 0xFFFF) * layout_words(p.layout);
    const View& view = f.views[d.view];
    const State& state = f.states[d.state];
    auto dot = [&](const Row& r, const double (&q)[4]) {
        return number(r[0]) * q[0] + number(r[1]) * q[1] + number(r[2]) * q[2] + number(r[3]) * q[3];
    };
    double at[4] = {0, 0, 0, 1}, q[3];
    for (uint32_t i = 0; i < 3; ++i) at[i] = number(v[layout_offset(p.layout, part::kPosition) + i]);
    const uint32_t rows = o.position + (p.layout & part::kMatrices ? v[0] & 63 : 0);
    for (uint32_t i = 0; i < 3; ++i) q[i] = dot(f.rows[rows + i], at);
    const bool flat = view.projection[6] != 0;
    const double w = flat ? 1 : -q[2], other = flat ? 1 : q[2];
    if (!(w > 0)) return false;
    depth = w;
    out.x = (number(view.projection[0]) * q[0] + number(view.projection[1]) * other) / w * number(view.viewport[0]) + number(view.viewport[3]) - 2.0 * bits(view.scissor[2], 0, 10);
    out.y = (number(view.projection[2]) * q[1] + number(view.projection[3]) * other) / w * number(view.viewport[1]) + number(view.viewport[4]) - 2.0 * bits(view.scissor[2], 10, 10);

    out.s = out.t = 0;
    if (coord == Object::kNone) return std::isfinite(out.x) && std::isfinite(out.y);
    const uint32_t source = p.coord_source[coord], from = bits(source, 7, 5);
    double c[4] = {0, 0, 1, 1};
    if (from == 0) {
        for (uint32_t i = 0; i < 3; ++i) c[i] = at[i];
    } else {
        if (from < 5) return false;  // made from a normal or a colour
        const uint16_t which = uint16_t(part::kCoord0 << (from - 5));
        if (!(p.layout & which)) return false;
        for (uint32_t i = 0; i < 2; ++i) c[i] = number(v[layout_offset(p.layout, which) + i]);
    }
    if (!(source & 4)) c[2] = 1;
    const uint32_t matrix = p.layout & part::kMatrices ? coord < 4 ? bits(v[0], 6 + 6 * coord, 6) : bits(v[1], 6 * (coord - 4), 6) : 0;
    const Row* const to = rows_instead ? rows_instead : &f.rows[state.coord_rows[coord] + matrix];
    out.s = dot(to[0], c) * (bits(state.coord_scale[2 * coord], 0, 16) + 1.0);
    out.t = dot(to[1], c) * (bits(state.coord_scale[2 * coord + 1], 0, 16) + 1.0);
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.s) && std::isfinite(out.t);
}

}  // namespace gx
