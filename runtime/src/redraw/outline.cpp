#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>

#include "pixels.h"

extern "C" {
#include <potracelib.h>
}

#define STBTT_assert(x) ((void)0)
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include <stb_truetype.h>
#pragma GCC diagnostic pop

namespace redraw {
namespace {

constexpr float kFine = 32;  // stb_truetype takes whole numbers

// `around`: how far the drawing starts from where the lines have 0
std::vector<uint8_t> filled(std::vector<stbtt_vertex>& lines, int w, int h, int around) {
    std::vector<uint8_t> out(size_t(w) * h * kTimes * kTimes);
    if (lines.empty()) return out;
    stbtt__bitmap to{w * kTimes, h * kTimes, w * kTimes, out.data()};
    stbtt_Rasterize(&to, 0.1f, lines.data(), int(lines.size()), kTimes / kFine, kTimes / kFine, 0, 0, around * kTimes, around * kTimes, 0, nullptr);
    return out;
}

struct Point {
    double x = 0, y = 0;
    friend Point operator+(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
    friend Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
    friend Point operator*(Point a, double f) { return {a.x * f, a.y * f}; }
    double length() const { return std::hypot(x, y); }
};

// How the edge goes round a corner of potrace's polygon: straight up to `from`, then to `to`.
struct Turn {
    Point from, to;
    bool sharp;
    double round;  // of a curve: how near its handles are to the corner
};

// `inside`: whether the texel at a point belongs to the shape
template <typename Inside> Turn turn(Point before, Point at, Point after, Inside&& inside) {
    // potrace finds the polygon with the fewest sides that is nowhere more than half a texel off. For a circle, the length of a side
    // times the angle to the next one is then about 4, whatever its size: longer sides are straight lines, which stay straight.
    constexpr double kArc = 4, kLonger = 1.5;
    const Point back = before - at, on = after - at;
    const double a = back.length(), b = on.length();
    if (a < 1e-6 || b < 1e-6) return {at, at, true, 0};
    const double angle = std::acos(std::clamp(-(back.x * on.x + back.y * on.y) / (a * b), -1.0, 1.0)), arc = kArc * kLonger / std::max(angle, 1e-3);
    Turn t{at + back * (std::min(a, arc) / 2 / a), at + on * (std::min(b, arc) / 2 / b), false, 0};
    // as potrace has it (Selinger, "Potrace: a polygon-based tracing algorithm", 2.3.3)
    const Point across = after - before;
    const double wide = std::abs(across.x) + std::abs(across.y), far = wide > 0 ? std::abs(back.x * on.y - back.y * on.x) / wide : 0;
    const double alpha = far > 1 ? (1 - 1 / far) / 0.75 : 0;
    // a corner between two lines is one if its last texel is there
    const Point middle = back * (1 / a) + on * (1 / b);
    const bool lines = angle > 1 && std::min(a, b) > arc && middle.length() > 1e-6 && inside(at + middle * (0.7 / middle.length()));
    t.sharp = alpha >= 1 || lines;
    t.round = std::clamp(alpha, 0.55, 1.0);
    return t;
}

}  // namespace

std::vector<uint8_t> filled(const std::vector<std::array<float, 2>>& corners, int w, int h) {
    std::vector<stbtt_vertex> lines;
    for (size_t i = 0; i <= corners.size() && !corners.empty(); i++) {
        stbtt_vertex v{};
        v.type = i ? STBTT_vline : STBTT_vmove;
        v.x = stbtt_vertex_type(std::lround(corners[i % corners.size()][0] * kFine)), v.y = stbtt_vertex_type(std::lround(corners[i % corners.size()][1] * kFine));
        lines.push_back(v);
    }
    return filled(lines, w, h, 0);
}

std::vector<bool> touches(int w, int h, int steps, int side, const std::function<bool(int, int)>& inside) {
    const int n = side < 2 ? h : w, across = side < 2 ? w : h;
    std::vector<bool> all(size_t(n), false);
    if (across < 4 * steps) return all;
    const auto at = [&](int along, int in) {
        const int deep = side % 2 ? across - 1 - in : in;
        return side < 2 ? inside(deep, along) : inside(along, deep);
    };
    for (int from = 0, to = 0; from < n; from = to + 1) {
        for (to = from; to < n && at(to, 0);) to++;
        const int more = 2 * steps;
        if (to == from || from < more || to > n - more || to - from > n / 4) continue;
        bool longer = true;
        for (int i = from - more; i < to + more && longer; i++) longer = at(i, steps);
        if (longer) std::fill(all.begin() + from, all.begin() + to, true);
    }
    return all;
}

// A box with its shadow, as large as the box and a little to the side: a rectangle without two equal corners that face each other.
// Their steps are corners, which a curve through them would round off.
static bool is_box_with_shadow(const Drawing& d) {
    const auto drawn = [&](int x, int y) { return bool(d.texels[size_t(y) * d.w + x] >> 31); };
    int x0 = d.w, x1 = 0, y0 = d.h, y1 = 0;
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++)
            if (drawn(x, y)) x0 = std::min(x0, x), x1 = std::max(x1, x + 1), y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
    if (x0 >= x1) return false;
    const int w = x1 - x0, h = y1 - y0;
    for (const bool to_right : {true, false}) {  // where the shadow falls, always down
        const auto at = [&](int x, int y) { return drawn(to_right ? x0 + x : x1 - 1 - x, y0 + y); };
        int across = 0, down = 0;
        while (across < w && !at(w - 1 - across, 0)) across++;
        while (down < h && !at(w - 1, down)) down++;
        if (!across || !down || across > w / 4 || down > h / 4) continue;
        bool same = true;
        for (int y = 0; y < h && same; y++)
            for (int x = 0; x < w && same; x++) same = at(x, y) == !((x >= w - across && y < down) || (x < across && y >= h - down));
        if (same) return true;
    }
    return false;
}

std::vector<uint8_t> outline(const Drawing& d) {
    if (is_box_with_shadow(d)) {
        std::vector<uint8_t> out;
        for (int y = 0; y < d.h * kTimes; y++)
            for (int x = 0; x < d.w * kTimes; x++) out.push_back(d.texels[size_t(y / kTimes) * d.w + x / kTimes] >> 31 ? 255 : 0);
        return out;
    }
    return outline(d.w, d.h, 1, [&](int x, int y) { return bool(d.texels[size_t(y) * d.w + x] >> 31); });
}

std::vector<uint8_t> outline(int w, int h, int steps, const std::function<bool(int, int)>& inside) {
    constexpr int kAround = 8;  // texels added on each side, so that a shape goes on behind the edge of its picture
    constexpr int kBits = 8 * sizeof(potrace_word);
    if (float(std::max(w, h) + 2 * kAround) * kFine > float(std::numeric_limits<stbtt_vertex_type>::max())) return {};
    const int around = kAround * steps, wide = w * steps + 2 * around, high = h * steps + 2 * around, words = (wide + kBits - 1) / kBits;
    auto mirrored = [](int v, int size) { return std::clamp(v < 0 ? -1 - v : v >= size ? 2 * size - 1 - v : v, 0, size - 1); };
    // A shape that ends at the edge goes on behind it, but not one that only touches it.
    std::array<std::vector<bool>, 4> touched;
    for (int side = 0; side < 4; side++) touched[side] = touches(w * steps, h * steps, steps, side, inside);
    auto drawn = [&](int x, int y) {
        x -= around, y -= around;
        const int u = mirrored(x, w * steps), v = mirrored(y, h * steps);
        if ((x < 0 && touched[0][v]) || (x >= w * steps && touched[1][v]) || (y < 0 && touched[2][u]) || (y >= h * steps && touched[3][u])) return false;
        return inside(u, v);
    };
    std::vector<potrace_word> bits(size_t(words) * high);
    for (int y = 0; y < high; y++)
        for (int x = 0; x < wide; x++)
            if (drawn(x, y)) bits[size_t(y) * words + x / kBits] |= potrace_word(1) << (kBits - 1 - x % kBits);
    const potrace_bitmap_t map{wide, high, words, bits.data()};
    const std::unique_ptr<potrace_param_t, decltype(&potrace_param_free)> how(potrace_param_default(), potrace_param_free);
    if (!how) return {};
    how->turdsize = 0;
    how->alphamax = 0, how->opticurve = 0;  // only its polygons
    const std::unique_ptr<potrace_state_t, decltype(&potrace_state_free)> traced(potrace_trace(how.get(), &map), potrace_state_free);
    if (!traced || traced->status != POTRACE_STATUS_OK) return {};

    std::vector<stbtt_vertex> lines;
    auto add = [&](int type, Point to, Point a = {}, Point b = {}) {
        auto fine = [&](double v) { return stbtt_vertex_type(std::lround(v * kFine / steps)); };
        stbtt_vertex v{};
        v.type = (unsigned char)type;
        v.x = fine(to.x), v.y = fine(to.y), v.cx = fine(a.x), v.cy = fine(a.y), v.cx1 = fine(b.x), v.cy1 = fine(b.y);
        lines.push_back(v);
    };
    for (const potrace_path_t* p = traced->plist; p; p = p->next) {
        const potrace_curve_t& c = p->curve;
        auto corner = [&](int i) { return Point{c.c[(i + c.n) % c.n][1].x, c.c[(i + c.n) % c.n][1].y}; };
        for (int i = 0; i < c.n; i++) {
            const Point at = corner(i);
            const Turn t = turn(corner(i - 1), at, corner(i + 1), [&](Point q) { return drawn(int(std::floor(q.x)), int(std::floor(q.y))) == (p->sign == '+'); });
            add(i ? STBTT_vline : STBTT_vmove, t.from);
            if (t.sharp) add(STBTT_vline, at), add(STBTT_vline, t.to);
            else add(STBTT_vcubic, t.to, t.from + (at - t.from) * t.round, t.to + (at - t.to) * t.round);
        }
        add(STBTT_vline, turn(corner(-1), corner(0), corner(1), [](Point) { return true; }).from);
    }
    return filled(lines, w, h, kAround);
}

void round_off(Drawing& d) {
    for (int side = 0; side < 4; side++) {
        const int n = side < 2 ? d.h : d.w, across = side < 2 ? d.w : d.h;
        const auto at = [&](int along, int in) -> uint32_t& {
            const int deep = side % 2 ? across - 1 - in : in;
            return side < 2 ? d.texels[size_t(along) * d.w + deep] : d.texels[size_t(deep) * d.w + along];
        };
        const auto touched = touches(d.w, d.h, 1, side, [&](int x, int y) { return bool(d.texels[size_t(y) * d.w + x] >> 31); });
        for (int from = 0; from < n; from++) {
            if (!touched[size_t(from)]) continue;
            int to = from;
            while (touched[size_t(to)]) to++;  // it never ends at a corner
            // still soft there: nothing is missing
            uint32_t most = 0, inside = 0;
            for (int i = from; i < to; i++) most = std::max(most, at(i, 0) >> 24), inside = std::max(inside, at(i, 1) >> 24);
            if (most * 16 < inside * 15) {
                from = to;
                continue;
            }
            struct Chord {
                float length = 0, middle = 0;
            };
            const auto chord = [&](int in) {
                Chord c;
                int first = from, last = to - 1;
                while (first > 0 && at(first - 1, in) >> 24) first--;
                while (last + 1 < n && at(last + 1, in) >> 24) last++;
                for (int i = first; i <= last; i++) {
                    const float a = float(at(i, in) >> 24) / 255;
                    c.length += a, c.middle += a * float(i);
                }
                c.middle /= c.length;
                return c;
            };
            // a circle's chords grow by less from line to line: longer ones belong to more than what touches the edge
            const Chord one = chord(1), two = chord(2);
            const float touching = float(to - from), growth = two.length * two.length - one.length * one.length;
            if (growth > 0 && one.length * one.length - touching * touching < 2 * growth) {
                const float high = std::min(one.length * one.length / growth, 1.0f);
                for (int i = std::max(0, int(one.middle - one.length / 2)); i <= std::min(n - 1, int(one.middle + one.length / 2 + 1)); i++) {
                    const float away = 2 * (float(i) - one.middle) / one.length;
                    uint32_t& t = at(i, 0);
                    t = (t & 0xFFFFFF) | uint32_t(float(std::max(most, inside)) * high * std::max(0.0f, 1 - away * away) + 0.5f) << 24;
                }
            }
            from = to;
        }
    }
}

}  // namespace redraw
