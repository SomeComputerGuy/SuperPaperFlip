// SPDX-License-Identifier: MPL-2.0
#include "side_view.h"

#include <algorithm>
#include <cmath>

namespace hud {

namespace {

constexpr float kGroundUp = 0.55f, kFlatUp = 0.05f, kWallUp = 0.3f;  // how much of a surface's direction goes up
constexpr float kThick = 24, kDeep = 60, kStepUp = 15, kWide = 16;   // game's measure: ground without an underside, water, the highest step, a ladder
constexpr float kFar = 30000;                                       // nothing that belongs to a room is as far away
constexpr float kFeet = 3.4f;                                       // map's: Storeys looks for an obstacle's floor so far below it

AreaKind kind_of(uint32_t a) { return a & Shape::Water ? Water : a & Shape::Spikes ? Spikes : a & Shape::Ladder ? Ladder : a & Shape::Cloud ? Cloud : Floor; }
bool near_enough(const Box& b) { return b.there() && std::ranges::all_of(b.low, [](float v) { return v > -kFar; }) && std::ranges::all_of(b.high, [](float v) { return v < kFar; }); }
bool at_depth(const Shape& s, float depth) { return s.box.low[2] <= depth && s.box.high[2] >= depth; }

// (b - a) x (c - a), of length 1
bool outwards(const Triangle& t, float (&n)[3]) {
    float u[3], v[3];
    for (int i = 0; i < 3; i++) u[i] = t.at[1][i] - t.at[0][i], v[i] = t.at[2][i] - t.at[0][i];
    for (int i = 0; i < 3; i++) n[i] = u[(i + 1) % 3] * v[(i + 2) % 3] - u[(i + 2) % 3] * v[(i + 1) % 3];
    const float l = std::hypot(n[0], n[1], n[2]);
    if (l < 1e-6f) return false;
    for (float& c : n) c /= l;
    return true;
}

struct Line {
    float x0, y0, x1, y1;  // from left to right
    float up;
    float at(float x) const { return x1 > x0 ? y0 + (y1 - y0) * std::clamp((x - x0) / (x1 - x0), 0.0f, 1.0f) : y0; }
};

// Where the shape is cut
std::vector<Line> cut(const Shape& s, float depth) {
    std::vector<Line> out;
    for (const Triangle& t : s.triangles) {
        float n[3], p[2][2];
        int ends = 0;
        if (!outwards(t, n)) continue;
        for (int k = 0; k < 3 && ends < 2; k++) {
            const float *a = t.at[k], *b = t.at[(k + 1) % 3];
            if ((a[2] < depth) == (b[2] < depth)) continue;
            const float f = (depth - a[2]) / (b[2] - a[2]);
            p[ends][0] = lerp(a[0], b[0], f), p[ends++][1] = lerp(a[1], b[1], f);
        }
        if (ends < 2 || std::hypot(p[0][0] - p[1][0], p[0][1] - p[1][1]) < 0.1f) continue;
        const int left = p[0][0] <= p[1][0] ? 0 : 1;
        out.push_back({p[left][0], p[left][1], p[1 - left][0], p[1 - left][1], n[1]});
    }
    return out;
}

struct Side {
    Ground ground;
    std::vector<uint8_t>& fate;
    void quad(float x0, float x1, float top0, float top1, float low0, float low1, AreaKind kind, uint8_t whose) {
        const auto x = [](float v) { return v * kSmaller; };
        ground.add({x(x0), 0, -x(top0), x(x1), 0, -x(top1), x(x1), 0, -x(low1)}, kind);
        ground.add({x(x0), 0, -x(top0), x(x1), 0, -x(low1), x(x0), 0, -x(low0)}, kind);
        fate.insert(fate.end(), 2, whose);
    }
    void solids(const std::vector<Line>& lines, AreaKind kind, uint8_t whose);
};

// Between its upper and its lower side a shape is solid; ground with nothing below is drawn as thick as a plank.
void Side::solids(const std::vector<Line>& lines, AreaKind kind, uint8_t whose) {
    std::vector<float> ends;
    for (const Line& l : lines)
        if (std::fabs(l.up) > kFlatUp && l.x1 - l.x0 > 0.01f) ends.push_back(l.x0), ends.push_back(l.x1);
    std::ranges::sort(ends);
    struct There { float y; const Line* line; };
    std::vector<There> all;
    for (size_t i = 1; i < ends.size(); i++) {
        const float x0 = ends[i - 1], x1 = ends[i], x = (x0 + x1) / 2;
        if (x1 - x0 < 0.05f) continue;
        all.clear();
        for (const Line& l : lines)
            if (std::fabs(l.up) > kFlatUp && l.x0 < x && l.x1 > x) all.push_back({l.at(x), &l});
        std::ranges::sort(all, [](const There& a, const There& b) { return a.y > b.y; });
        for (size_t k = 0; k < all.size(); k++) {
            const Line& top = *all[k].line;
            if (top.up < 0) continue;
            const bool more = k + 1 < all.size(), solid = more && all[k + 1].line->up < 0 && all[k].y - all[k + 1].y > 0.5f;
            const float thick = more && !solid ? std::clamp((all[k].y - all[k + 1].y) * 0.6f, 1.0f, kThick) : kThick;
            const float low0 = solid ? all[k + 1].line->at(x0) : top.at(x0) - thick, low1 = solid ? all[k + 1].line->at(x1) : top.at(x1) - thick;
            quad(x0, x1, top.at(x0), top.at(x1), low0, low1, kind, whose);
        }
    }
}

}  // namespace

Ground ground_from_above(const Live& live) {
    Ground out;
    for (size_t i = 0; i < live.shapes.size(); i++) {
        const Shape& s = *live.shapes[i];
        if (!s.counts(true) || live.moves[i] || !near_enough(s.box)) continue;
        const AreaKind kind = kind_of(s.attributes);
        for (const Triangle& t : s.triangles) {
            float n[3], c[9];
            if (!outwards(t, n)) continue;
            for (int k = 0; k < 9; k++) c[k] = t.at[k / 3][k % 3] * kSmaller;
            const float low = std::min({c[1], c[4], c[7]}), high = std::max({c[1], c[4], c[7]});
            if (n[1] > kGroundUp) {
                out.add(c, kind);
            } else if (std::fabs(n[1]) < kWallUp && kind == Floor && high - low > kStepUp * kSmaller) {
                c[1] = c[4] = c[7] = low + kFeet;
                out.add(c, Obstacle);
            }
        }
    }
    return out;
}

void turn_round(Ground& g, bool from_above) {
    for (size_t i = 0; i < g.floor.size(); i += 3) {
        g.floor[i] = -g.floor[i];
        if (from_above) g.floor[i + 2] = -g.floor[i + 2];
    }
    if (!from_above)  // the corners go round the same way as before
        for (size_t i = 0; i < g.floor.size(); i += 9) std::swap_ranges(&g.floor[i + 3], &g.floor[i + 6], &g.floor[i + 6]);
}

Ground side_view(const Live& live, float depth, std::vector<uint8_t>& fate) {
    fate.clear();
    Side out{{}, fate};
    std::vector<std::pair<Line, uint8_t>> walls;
    float low = kMost, high = kLeast, lowest = kMost, highest = kLeast;
    for (size_t i = 0; i < live.shapes.size(); i++) {
        const Shape& s = *live.shapes[i];
        if (!s.counts(false) || live.moves[i] || !near_enough(s.box)) continue;
        const uint8_t whose = at_depth(s, depth) ? Storeys::Own : Storeys::Other;
        const float edge = std::min(0.5f, (s.box.high[2] - s.box.low[2]) / 2);  // at its very end there is nothing to cut
        const float at = whose == Storeys::Own ? std::clamp(depth, s.box.low[2] + edge, s.box.high[2] - edge) : s.box.middle(2);
        const AreaKind kind = kind_of(s.attributes);
        const Box& b = s.box;
        if (kind == Ladder) {
            const float middle = b.middle(0), half = std::max(b.high[0] - b.low[0], kWide) / 2;
            out.quad(middle - half, middle + half, b.high[1], b.high[1], b.low[1], b.low[1], kind, whose);
            continue;
        }
        const std::vector<Line> lines = cut(s, at);
        if (kind == Water) {
            for (const Line& l : lines)
                if (const float foot = b.high[1] - b.low[1] > kStepUp ? b.low[1] : b.low[1] - kDeep; l.up > kGroundUp) out.quad(l.x0, l.x1, l.y0, l.y1, foot, foot, kind, whose);
            continue;
        }
        out.solids(lines, kind, whose);
        for (const Line& l : lines) {
            if (l.up > kGroundUp) lowest = std::min({lowest, l.y0, l.y1}), highest = std::max({highest, l.y0, l.y1});
            if (l.up > kGroundUp && whose == Storeys::Own) low = std::min({low, l.y0, l.y1}), high = std::max({high, l.y0, l.y1});
            if (std::fabs(l.up) < kFlatUp) walls.push_back({l, whose});
        }
    }
    // The walls at the ends of a room go up to the sky and down to nothing.
    if (low > high) low = lowest, high = highest;
    low -= kThick, high += kDeep;
    for (const auto& [l, whose] : walls) {
        const float top = std::min(std::max(l.y0, l.y1), high), foot = std::max(std::min(l.y0, l.y1), low), x = l.x0 * kSmaller;
        if (top - foot <= kStepUp) continue;
        out.ground.add({x, 0, -top * kSmaller, l.x1 * kSmaller, 0, -foot * kSmaller, x, 0, -foot * kSmaller}, Obstacle);
        fate.push_back(whose);
    }
    return std::move(out.ground);
}

uint64_t depth_key(const Live& live, float depth) {
    uint64_t key = 1;
    for (size_t i = 0; i < live.shapes.size(); i++)
        if (live.shapes[i]->counts(false) && !live.moves[i]) key = key * 0x100000001B3u + at_depth(*live.shapes[i], depth);  // as in side_view()
    return key;
}

}  // namespace hud
