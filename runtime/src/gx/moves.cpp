// SPDX-License-Identifier: MPL-2.0
#include "gx/moves.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>

#include "gx/hash.h"

namespace gx {
namespace {

constexpr float kJump = 48;     // of the game's pixels from one picture to the next: taken for a jump, unless it was about as fast before
constexpr float kFaster = 4;    // times as fast as before is still taken for the same movement
constexpr uint32_t kMostPairs = 4096;

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }
constexpr float signed_part(uint32_t v, unsigned low) { return float(int32_t(v << (21 - low)) >> 21) / 255; }

bool passes(uint32_t how, float a, float reference) {
    constexpr float e = 0.5f / 255;
    switch (how) {
    case 0: return false;
    case 1: return a < reference - e;
    case 2: return std::fabs(a - reference) < e;
    case 3: return a < reference + e;
    case 4: return a > reference + e;
    case 5: return std::fabs(a - reference) > e;
    case 6: return a > reference - e;
    default: return true;
    }
}

// The alpha that the texture stages make when the texture has `texture`.
float alpha_of(const Pipeline& p, const State& s, float raster, float texture) {
    float r[4];
    for (int i = 0; i < 4; ++i) r[i] = signed_part(s.tev_colors[2 * i], 12);
    for (unsigned i = 0; i < p.stages; ++i) {
        const uint32_t a = p.alpha_in[i], k = bits(p.constants[i], 5, 5);
        const auto constant = [&]() -> float {
            if (k < 8) return 1 - float(k) / 8;
            if (k < 16) return 0;
            const uint32_t* w = s.tev_constants + 2 * (k & 3);
            constexpr unsigned kLow[4] = {0, 12, 0, 12};
            const unsigned part = (k - 16) >> 2;
            return signed_part(w[part == 1 || part == 2], kLow[part]);
        };
        const auto in = [&](uint32_t n) -> float {
            return n < 4 ? r[n] : n == 4 ? (p.order[i] >> 6 & 1 ? texture : 1) : n == 5 ? raster : n == 6 ? constant() : 0;
        };
        const float x = in(bits(a, 13, 3)), y = in(bits(a, 10, 3)), z = in(bits(a, 7, 3)), d = in(bits(a, 4, 3));
        float v = d;
        if (const uint32_t bias = bits(a, 16, 2); bias != 3) {
            constexpr float kScale[4] = {1, 2, 4, 0.5f};
            const float mixed = x + (y - x) * z;
            v = (d + (a >> 18 & 1 ? -mixed : mixed) + (bias == 1 ? 0.5f : bias == 2 ? -0.5f : 0)) * kScale[bits(a, 20, 2)];
        }
        r[bits(a, 22, 2)] = std::clamp(v, a >> 19 & 1 ? 0.0f : -4.0f, a >> 19 & 1 ? 1.0f : 4.0f);
    }
    return std::clamp(r[0], 0.0f, 1.0f);
}

// How much alpha the texture needs so that the draw hides what is behind it, or with `over`, so that it can be seen at all: 0 always, above 1 never.
float least_alpha(const Pipeline& p, const State& s, float raster, bool over) {
    constexpr float kSeen = 0.1f;
    if (!(p.blend & 8)) return 2;  // it leaves the colours alone
    bool half = false;
    if (over) {
    } else if (p.blend & 1) {
        const uint32_t behind = bits(p.blend, 5, 3);
        if (p.blend >> 11 & 1 || (behind != 0 && behind != 5)) return 2;  // light on what is there
        half = behind == 5;
    } else if (p.blend & 2) {
        return 2;
    }
    const auto hides = [&](float texture) {
        const float a = alpha_of(p, s, raster, texture);
        if ((half && a < 0.5f) || (over && p.blend & 1 && a < kSeen)) return false;
        const bool first = passes(bits(p.alpha_test, 0, 3), a, float(s.alpha & 255) / 255), second = passes(bits(p.alpha_test, 3, 3), a, float(s.alpha >> 8 & 255) / 255);
        switch (p.alpha_test >> 6) {
        case 0: return first && second;
        case 1: return first || second;
        case 2: return first != second;
        default: return first == second;
        }
    };
    if (hides(0)) return 0;
    if (!hides(1)) return 2;
    float low = 0, high = 1;
    for (int i = 0; i < 6; ++i) {
        const float middle = (low + high) / 2;
        (hides(middle) ? high : low) = middle;
    }
    return high;
}

float at(const float row[4], const std::array<float, 3>& p) { return row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3]; }

}  // namespace

Moves::Way Moves::take(const Scene& s) {
    const Frame& f = s.frame;
    std::swap(now_, before_);
    now_.things.clear(), now_.order.clear(), now_.vertices.assign(f.vertices.begin(), f.vertices.end());
    things.clear(), draws.clear(), counts = {};

    std::vector<uint32_t> times(f.views.size());
    uint32_t state = ~0u, pipeline = ~0u;
    std::array<float, 256> known;  // least_alpha() for each alpha of a vertex; negative: not asked yet
    int slot = -1;
    uint32_t coordinate = 0, channel = 3;
    bool one_coordinate = true;  // where its textures lie; a pattern that slides over one that stands does not move what is seen
    const auto add = [&](uint32_t n, bool over) {
        const DrawCall& d = f.draws[n];
        const Pipeline& p = s.pipelines[d.pipeline];
        if (p.topology != Topology::Triangles || p.cull == 3 || s.skip[n]) return;
        const State& st = f.states[d.state];
        const std::vector<uint32_t>& words = d.vertices_in_frame ? f.vertices : s.cached;
        const uint32_t stride = layout_words(p.layout), place = layout_offset(p.layout, part::kPosition);
        if (d.state != state || d.pipeline != pipeline) {
            state = d.state, pipeline = d.pipeline;
            slot = -1;
            for (unsigned i = 0; i < p.stages && slot < 0; ++i)
                if (p.order[i] >> 6 & 1) slot = p.order[i] & 7, coordinate = p.order[i] >> 3 & 7, channel = bits(p.swap[2 * bits(p.alpha_in[i], 2, 2) + 1], 2, 2);
            one_coordinate = true;
            for (unsigned i = 0; i < p.stages; ++i) one_coordinate &= !(p.order[i] >> 6 & 1) || (p.order[i] >> 3 & 7) == coordinate;
            known.fill(-1);
        }
        Draw out{n, uint32_t(things.size()), 0, 0, d.first_index, 0, place, slot, channel, 0, false, false, true, d.vertices_in_frame && !over && one_coordinate, over, one_coordinate};
        const uint32_t source = slot >= 0 && coordinate < p.coords ? p.coord_source[coordinate] : ~0u;
        const bool has_coordinate = source != ~0u && bits(source, 4, 3) == 0;
        uint32_t size[2] = {1, 1};
        if (has_coordinate) {
            const uint32_t from = bits(source, 7, 5);
            if (from >= 5 && from <= 12 && p.layout >> (from + 1) & 1) out.coord = layout_offset(p.layout, uint16_t(1u << (from + 1))), out.from_position = false;
            const TextureUse& use = f.textures[d.textures].slot[slot];
            out.wraps_x = bits(use.mode0, 0, 2) != 0, out.wraps_y = bits(use.mode0, 2, 2) != 0;
            size[0] = bits(use.image, 0, 10) + 1, size[1] = bits(use.image, 10, 10) + 1;
        }

        // The alpha of a vertex belongs to its object alone. Neighbours that are seen alike are one draw.
        constexpr float kAlike = 1.0f / 16;
        const bool lit = p.alpha_control[0] & 1, coloured = lit && p.layout & (part::kColor0 | part::kColor1);
        const uint32_t colour = layout_offset(p.layout, p.layout & part::kColor0 ? part::kColor0 : part::kColor1);
        const size_t before = draws.size();
        for (uint32_t i = 0, index = d.first_index; i < d.object_count; ++i) {
            const ObjectIdentity& id = f.identities[d.first_object + i];
            const uint32_t at = f.objects[d.first_object + i].vertices + colour, indices = index_count(id.primitive, id.vertices);
            const uint32_t raster = !lit ? st.material[0] & 255 : coloured && at < words.size() ? words[at] >> 24 : 255;
            float& least = known[raster];
            if (least < 0) least = least_alpha(p, st, float(raster) / 255, over);
            if (least <= 1 && (has_coordinate || least <= 0 || slot < 0)) {
                Draw* const last = draws.size() > before ? &draws.back() : nullptr;
                if (last && last->first_object + last->objects == i && (last->least > 0) == (least > 0) && std::fabs(last->least - least) < kAlike) ++last->objects, last->index_count += indices;
                else {
                    out.first_object = i, out.objects = 1, out.first_index = index, out.index_count = indices;
                    out.slot = least > 0 ? slot : -1, out.least = least;
                    draws.push_back(out);
                }
            }
            index += indices;
        }
        if (draws.size() == before) return;
        if (!over) times[d.view] += d.object_count;

        const View& v = f.views[d.view];
        float see[6];
        std::memcpy(see, v.projection, sizeof see);
        const ToPicture& to = s.at[n];
        for (uint32_t i = 0; i < d.object_count; ++i) {
            const Object& o = f.objects[d.first_object + i];
            const ObjectIdentity& id = f.identities[d.first_object + i];
            Known k{};
            k.own = d.vertices_in_frame, k.layout = p.layout, k.vertices = o.vertices, k.count = id.vertices;
            uint32_t position = o.position;
            if (p.layout & part::kMatrices && o.vertices < words.size()) position += words[o.vertices] & 63, counts.several_matrices += !over;
            float e[3][4] = {};
            if (position + 3 <= f.rows.size()) std::memcpy(e, &f.rows[position], sizeof e);
            if (o.vertices + place + 3 <= words.size()) std::memcpy(k.first.data(), &words[o.vertices + place], sizeof k.first);
            for (int c = 0; c < 4; ++c) {
                const float one = c == 3 ? 1.0f : 0.0f;
                const bool flat = v.projection[6];
                const float w = flat ? one : -e[2][c];
                const float x = see[0] * e[0][c] + see[1] * (flat ? one : e[2][c]), y = see[2] * e[1][c] + see[3] * (flat ? one : e[2][c]), z = -(see[4] * e[2][c] + see[5] * one);
                k.place.clip[0][c] = x * to.times[0] + w * to.plus[0];
                k.place.clip[1][c] = y * to.times[1] + w * to.plus[1];
                k.place.clip[2][c] = z * to.times[2] + w * to.plus[2];
                k.place.clip[3][c] = w;
            }
            if (has_coordinate)
                for (uint32_t c = 0; c < 2; ++c) {
                    const uint32_t row = to.rows[coordinate] + c, own = uint32_t(f.rows.size());
                    float* const r = k.place.coord[c];
                    if (row < own) std::memcpy(r, &f.rows[row], 16);
                    else if (row - own < s.more.size()) std::memcpy(r, &s.more[row - own], 16);
                    const float times = float(bits(st.coord_scale[2 * coordinate + c], 0, 16) + 1) / float(size[c]);
                    // a coordinate of the vertex has 1 for its third and fourth number
                    if (!out.from_position) r[3] += r[2], r[2] = 0;
                    for (int j = 0; j < 4; ++j) r[j] *= times;
                }
            things.push_back({k.place, k.place, o.vertices, o.vertices});
            if (over) continue;
            // without a list only what it looks like tells it from others; the order is the same from picture to picture
            struct { uint32_t list, place, vertices, kind; } name{id.list, id.place, id.vertices, uint32_t(id.primitive)};
            if (!id.list) name.place = slot >= 0 ? f.textures[d.textures].slot[slot].address : 0, name.kind |= p.layout << 8;
            k.key = hash64(&name, sizeof name);
            now_.things.push_back(k);
        }
    };
    for (uint32_t n = s.from; n < s.to; ++n) add(n, false);
    counts.things = uint32_t(things.size());
    now_.flat = !f.views.empty() && f.views[size_t(std::ranges::max_element(times) - times.begin())].projection[6] != 0;
    vertices = now_.vertices;
    vertices.insert(vertices.end(), before_.vertices.begin(), before_.vertices.end());
    const uint32_t before_at = uint32_t(now_.vertices.size());

    const auto way = [&](const Known& a, const Known& b, const std::array<float, 3>& first) -> float {  // pixels from b to a; negative: it is behind the camera
        const float wa = at(a.place.clip[3], a.first), wb = at(b.place.clip[3], first);
        if (!(wa > 0) || !(wb > 0)) return -1;
        return std::hypot((at(a.place.clip[0], a.first) / wa - at(b.place.clip[0], first) / wb) * s.width / 2, (at(a.place.clip[1], a.first) / wa - at(b.place.clip[1], first) / wb) * s.height / 2);
    };
    const auto pair = [&](uint32_t n, uint32_t m) {
        Known& a = now_.things[n];
        const Known& b = before_.things[m];
        const bool own = a.own && b.own && a.layout == b.layout;
        const float moved = way(a, b, own ? b.first : a.first);
        ++counts.found, counts.own_found += a.own;
        a.moved = moved < 0 ? b.moved : moved;
        counts.seen += moved >= 0;
        if (moved > kJump && moved > kFaster * b.moved) {
            ++counts.jumped;
            return;
        }
        things[n].before = b.place;
        if (own) things[n].vertices_before = before_at + b.vertices;
    };
    const auto sort = [](Picture& p) {
        for (uint32_t n = 0; n < p.things.size(); ++n) p.order.emplace_back(p.things[n].key, n);
        std::ranges::sort(p.order);
    };
    if (std::ranges::equal(now_.things, before_.things, {}, &Known::key, &Known::key)) {  // as in most pictures
        std::swap(now_.order, before_.order);
        for (uint32_t n = 0; has_before_ && n < counts.things; ++n) pair(n, n);
    } else {
        sort(now_);
        if (before_.order.empty()) sort(before_);
        const auto &a = now_.order, &b = before_.order;
        for (size_t n = 0, m = 0; has_before_ && n < a.size();) {
            const uint64_t key = a[n].first;
            size_t n1 = n, m1 = m;
            while (n1 < a.size() && a[n1].first == key) ++n1;
            while (m < b.size() && b[m].first < key) ++m;
            for (m1 = m; m1 < b.size() && b[m1].first == key;) ++m1;
            if (n1 - n == m1 - m) {
                for (; n < n1; ++n, ++m) pair(a[n].second, b[m].second);
            } else if ((n1 - n) * (m1 - m) <= kMostPairs) {  // one came or went: each is the one that is nearest
                for (; n < n1; ++n) {
                    uint32_t best = ~0u;
                    float least = kJump;
                    for (size_t i = m; i < m1; ++i)
                        if (const float w = way(now_.things[a[n].second], before_.things[b[i].second], before_.things[b[i].second].first); w >= 0 && w < least) best = b[i].second, least = w;
                    if (best != ~0u) pair(a[n].second, best);
                }
            }
            n = n1, m = m1;
        }
    }
    bool moves = false;
    const auto same_vertices = [&](uint32_t n) {
        const Known& k = now_.things[n];
        const size_t words = size_t(k.count) * layout_words(k.layout), a = k.vertices, b = things[n].vertices_before;
        return a == b || (a + words <= vertices.size() && b + words <= vertices.size() && !std::memcmp(&vertices[a], &vertices[b], words * 4));
    };
    for (uint32_t n = 0; n < counts.things; ++n) {
        const Thing& t = things[n];
        const bool own = now_.things[n].own;
        counts.own_vertices += own;
        if (!moves) moves = std::memcmp(&t.now, &t.before, sizeof t.now) || (own && !same_vertices(n));
    }
    state = pipeline = ~0u;
    for (uint32_t n = s.to; n < s.over; ++n) add(n, true);
    for (size_t n = 0; n < draws.size(); ++n)
        for (size_t i = draws[n].first_thing + draws[n].first_object, end = i + draws[n].objects; i < end && draws[n].one_coordinate && !draws[n].slides; ++i)
            draws[n].slides = std::memcmp(things[i].now.coord, things[i].before.coord, sizeof things[i].now.coord) != 0;
    if (!std::exchange(has_before_, true)) return Way::First;
    if (now_.flat != before_.flat) return Way::OtherView;
    if (counts.found * 2 < counts.things) return Way::OtherRoom;
    if (counts.jumped * 2 > counts.seen) return Way::Jump;
    return moves ? Way::Moves : Way::Stands;
}

}  // namespace gx
