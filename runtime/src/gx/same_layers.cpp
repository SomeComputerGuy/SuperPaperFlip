// SPDX-License-Identifier: MPL-2.0
#include "gx/same_layers.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "gx/vertices.h"

namespace gx {
namespace {

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }

// One texture with one level and one filter, one colour that is the same everywhere, and nothing but the alpha test
// decides about a pixel.
bool possible(const Frame& f, const DrawCall& d, const Pipeline& p) {
    if (p.topology != Topology::Triangles || d.index_count != 6 || d.object_count != 1) return false;
    if (p.stages > 4 || p.coords != 1 || p.colors > 1 || p.indirect_stages || p.vertex_flags || p.flags || p.layout & part::kMatrices) return false;
    for (uint32_t i = 0; i < p.stages; ++i)
        if (p.indirect[i]) return false;
    if (p.depth || p.depth_texture || p.pixel_format & 0x40 || p.blend & 3 || p.alpha_test == 0x3F) return false;
    if (p.colors && (p.color_control[0] & 3 || p.alpha_control[0] & 3)) return false;
    const uint32_t from = bits(p.coord_source[0], 7, 5);
    if (bits(p.coord_source[0], 4, 3) || p.coord_source[0] & 2 || from < 5 || from > 12) return false;
    const TextureSet& t = f.textures[d.textures];
    if (!std::has_single_bit(t.used)) return false;
    const uint32_t mode = t.slot[std::countr_zero(t.used)].mode0;
    return bits(mode, 5, 2) == 0 && bits(mode, 4, 1) == bits(mode, 7, 1);
}

bool same_state(const State& a, const State& b) {
    State x = a, y = b;
    x.coord_rows[0] = y.coord_rows[0] = 0;
    x.material[0] = y.material[0] = 0;
    return !std::memcmp(&x, &y, sizeof x);
}

// Layers that the game moves together differ by less than anybody can see.
bool same_row(const Row& a, const Row& b) {
    for (int i = 0; i < 4; ++i) {
        if (a[i] == b[i]) continue;
        float x, y;
        std::memcpy(&x, &a[i], 4);
        std::memcpy(&y, &b[i], 4);
        if (!(std::fabs(x - y) < 1e-9f)) return false;
    }
    return true;
}

}  // namespace

Layers same_layers(const Frame& f, const std::vector<Pipeline>& pipelines, const std::vector<uint32_t>& cached, uint32_t first, uint32_t end) {
    const DrawCall& d = f.draws[first];
    const Pipeline& p = pipelines[d.pipeline];
    if (first + 1 >= end || f.draws[first + 1].pipeline != d.pipeline || !possible(f, d, p)) return {1, false};
    const uint32_t* const index = &f.indices[d.first_index];
    uint32_t last = 0;
    for (uint32_t i = 0; i < 6; ++i) {
        if (index[i] >> 16) return {1, false};
        last = std::max(last, index[i]);
    }
    const Object& o = f.objects[d.first_object];
    const size_t words = size_t(last + 1) * layout_words(p.layout);
    uint32_t count = 1;
    bool moved = false;
    for (; count < kMostLayers && first + count < end; ++count) {
        const DrawCall& e = f.draws[first + count];
        if (e.pipeline != d.pipeline || e.view != d.view || e.vertices_in_frame != d.vertices_in_frame || !possible(f, e, p)) break;
        if (f.textures[e.textures].used != f.textures[d.textures].used || !std::equal(index, index + 6, &f.indices[e.first_index])) break;
        if (!same_state(f.states[d.state], f.states[e.state])) break;
        const Object& other = f.objects[e.first_object];
        const uint32_t* const vertices = (d.vertices_in_frame ? f.vertices : cached).data();
        if (!std::equal(vertices + o.vertices, vertices + o.vertices + words, vertices + other.vertices)) break;
        bool same = true;
        for (uint32_t i = 0; i < 3; ++i) same &= f.rows[o.position + i] == f.rows[other.position + i];
        if (!same) break;
        for (uint32_t i = 0; i < 2; ++i) moved |= !same_row(f.rows[f.states[d.state].coord_rows[0] + i], f.rows[f.states[e.state].coord_rows[0] + i]);
    }
    return {count, moved};
}

TextureSet textures_of_layers(const Frame& f, uint32_t first, uint32_t count) {
    TextureSet r{};
    for (uint32_t i = 0; i < count; ++i) {
        const TextureSet& t = f.textures[f.draws[first + i].textures];
        r.slot[i] = t.slot[std::countr_zero(t.used)];
        r.used |= 1u << i;
    }
    return r;
}

}  // namespace gx
