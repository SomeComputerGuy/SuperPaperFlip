#include <algorithm>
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

std::vector<uint8_t> outline(const Drawing& d) {
    return outline(d.w, d.h, 1, [&](int x, int y) { return bool(d.texels[size_t(y) * d.w + x] >> 31); });
}

std::vector<uint8_t> outline(int w, int h, int steps, const std::function<bool(int, int)>& inside) {
    constexpr int kAround = 8;  // texels added on each side, so that a shape goes on behind the edge of its picture
    constexpr int kBits = 8 * sizeof(potrace_word);
    if (float(std::max(w, h) + 2 * kAround) * kFine > float(std::numeric_limits<stbtt_vertex_type>::max())) return {};
    const int around = kAround * steps, wide = w * steps + 2 * around, high = h * steps + 2 * around, words = (wide + kBits - 1) / kBits;
    auto mirrored = [](int v, int size) { return std::clamp(v < 0 ? -1 - v : v >= size ? 2 * size - 1 - v : v, 0, size - 1); };
    auto drawn = [&](int x, int y) { return inside(mirrored(x - around, w * steps), mirrored(y - around, h * steps)); };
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

}  // namespace redraw
