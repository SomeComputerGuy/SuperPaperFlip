#include "fit.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>

namespace redraw {
namespace {

struct Point {
    double x = 0, y = 0;
    friend Point operator+(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
    friend Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
    friend Point operator*(Point a, double f) { return {a.x * f, a.y * f}; }
    double length() const { return std::sqrt(x * x + y * y); }
    Point unit() const { return *this * (1 / std::max(length(), 1e-9)); }
};
double dot(Point a, Point b) { return a.x * b.x + a.y * b.y; }
using Line = std::vector<Point>;

constexpr int kPad = 6;    // texels round the drawing, so that a shape goes on behind the edge of its picture
constexpr int kLargest = 160 * 160;  // texels: a larger drawing has enough of them to be traced
constexpr int kMostParts = 40;        // more are a pattern, no few simple shapes
constexpr int kFiner = 4;  // for finding the middle of a line

struct Field {
    int w = 0, h = 0;
    std::vector<float> v;
    Field(int w, int h) : w(w), h(h), v(size_t(w) * h) {}
    float& operator()(int x, int y) { return v[size_t(y) * w + x]; }
    float operator()(int x, int y) const { return v[size_t(y) * w + x]; }
    float at(int x, int y) const { return x < 0 || y < 0 || x >= w || y >= h ? 0 : (*this)(x, y); }
};

// ---- small mathematics

// Solves a * x = b; `a` has b.size() rows. False: it has no solution.
bool solve(std::vector<double> a, std::vector<double>& b) {
    const size_t n = b.size();
    for (size_t i = 0; i < n; i++) {
        size_t best = i;
        for (size_t r = i + 1; r < n; r++)
            if (std::abs(a[r * n + i]) > std::abs(a[best * n + i])) best = r;
        if (std::abs(a[best * n + i]) < 1e-12) return false;
        for (size_t c = 0; c < n && best != i; c++) std::swap(a[i * n + c], a[best * n + c]);
        std::swap(b[i], b[best]);
        for (size_t r = 0; r < n; r++) {
            if (r == i) continue;
            const double f = a[r * n + i] / a[i * n + i];
            for (size_t c = i; c < n; c++) a[r * n + c] -= f * a[i * n + c];
            b[r] -= f * b[i];
        }
    }
    for (size_t i = 0; i < n; i++) b[i] /= a[i * n + i];
    return true;
}

double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::ranges::nth_element(v, v.begin() + long(v.size() / 2));
    return v[v.size() / 2];
}

// How far each point of `a` is from the nearest of `b`.
std::vector<double> gaps(const Line& a, const Line& b) {
    std::vector<double> out;
    for (const Point& p : a) {
        double best = 1e18;
        for (const Point& q : b) best = std::min(best, (p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y));
        out.push_back(std::sqrt(best));
    }
    return out;
}

double area_of_box(const Line& l) {
    const auto [x0, x1] = std::ranges::minmax(l, {}, &Point::x);
    const auto [y0, y1] = std::ranges::minmax(l, {}, &Point::y);
    return (x1.x - x0.x) * (y1.y - y0.y);
}

Point middle(const Line& l) { return std::accumulate(l.begin(), l.end(), Point{}) * (1.0 / double(l.size())); }

// ---- the edge of a place, and its connected parts

// The lines where `f` is one half, closed; the texel 0, 0 has its middle at 0.5, 0.5.
std::vector<Line> contours(const Field& f) {
    struct Crossing {
        Point p;
        int next[2] = {-1, -1};
    };
    std::map<int, Crossing> all;  // by the side between two texels
    auto side = [&](int x, int y, bool down) {
        const int id = 2 * (y * f.w + x) + down;
        if (!all.contains(id)) {
            const float a = f(x, y), b = down ? f(x, y + 1) : f(x + 1, y), t = (0.5f - a) / (b - a);
            all[id].p = {x + 0.5 + (down ? 0 : t), y + 0.5 + (down ? t : 0)};
        }
        return id;
    };
    auto join = [&](int a, int b) {
        for (const auto& [i, j] : {std::pair{a, b}, {b, a}}) all[i].next[all[i].next[0] >= 0] = j;
    };
    for (int y = 0; y + 1 < f.h; y++)
        for (int x = 0; x + 1 < f.w; x++) {
            const bool a = f(x, y) > 0.5f, b = f(x + 1, y) > 0.5f, c = f(x, y + 1) > 0.5f, d = f(x + 1, y + 1) > 0.5f;
            std::vector<int> s;
            if (a != b) s.push_back(side(x, y, false));
            if (b != d) s.push_back(side(x + 1, y, true));
            if (c != d) s.push_back(side(x, y + 1, false));
            if (a != c) s.push_back(side(x, y, true));
            if (s.size() == 2) join(s[0], s[1]);
            if (s.size() == 4) {
                const bool same = (f(x, y) + f(x + 1, y) + f(x, y + 1) + f(x + 1, y + 1) > 2) == a;
                same ? (join(s[0], s[1]), join(s[2], s[3])) : (join(s[0], s[3]), join(s[1], s[2]));
            }
        }
    std::vector<Line> out;
    while (!all.empty()) {
        Line l;
        int before = -1, at = all.begin()->first;
        while (all.contains(at)) {
            const Crossing c = all[at];
            all.erase(at);
            l.push_back(c.p);
            const int next = c.next[0] != before && all.contains(c.next[0]) ? c.next[0] : c.next[1];
            before = at, at = next;
        }
        if (l.size() > 4) out.push_back(std::move(l));
    }
    return out;
}

// Numbers the parts of `on` from 1; texels that touch at a corner belong together.
int parts(const std::vector<uint8_t>& on, int w, int h, std::vector<int>& number) {
    number.assign(on.size(), 0);
    int n = 0;
    std::vector<int> open;
    for (int i = 0; i < w * h; i++) {
        if (!on[size_t(i)] || number[size_t(i)]) continue;
        number[size_t(i)] = ++n;
        open.push_back(i);
        while (!open.empty()) {
            const int j = open.back(), x = j % w, y = j / w;
            open.pop_back();
            for (int v = std::max(y - 1, 0); v <= std::min(y + 1, h - 1); v++)
                for (int u = std::max(x - 1, 0); u <= std::min(x + 1, w - 1); u++)
                    if (const size_t k = size_t(v) * w + u; on[k] && !number[k]) number[k] = n, open.push_back(int(k));
        }
    }
    return n;
}

// A closed line as points at even distances.
Line even(const Line& l, double step) {
    std::vector<double> way{0};
    for (size_t i = 0; i < l.size(); i++) way.push_back(way.back() + (l[(i + 1) % l.size()] - l[i]).length());
    const int n = std::max(12, int(way.back() / step));
    Line out;
    size_t i = 0;
    for (int k = 0; k < n; k++) {
        const double at = way.back() * k / n;
        while (i + 1 < l.size() && way[i + 1] <= at) i++;
        out.push_back(l[i] + (l[(i + 1) % l.size()] - l[i]) * ((at - way[i]) / std::max(way[i + 1] - way[i], 1e-9)));
    }
    return out;
}

// ---- ovals

// A closed line with as few bends as fit the edge `l`: an ellipse, an egg, or one step more. Where it is near `hidden`, it isn't seen.
Line oval(const Line& l, const Line& hidden, double most, double usual) {
    constexpr int kPoints = 360;
    static const std::array<std::array<double, 7>, kPoints> waves = [] {
        std::array<std::array<double, 7>, kPoints> out;
        for (int i = 0; i < kPoints; i++) {
            const double t = 2 * std::numbers::pi * i / kPoints;
            out[size_t(i)] = {1, std::cos(t), std::sin(t), std::cos(2 * t), std::sin(2 * t), std::cos(3 * t), std::sin(3 * t)};
        }
        return out;
    }();
    const Line p = even(l, 0.35);
    if (p.size() < 16) return {};
    std::vector<uint8_t> seen(p.size(), 1);
    if (!hidden.empty()) {
        const std::vector<double> far = gaps(p, hidden);
        for (size_t i = 0; i < p.size(); i++) seen[i] = far[i] > 1.9;
    }
    const auto count = size_t(std::ranges::count(seen, 1));
    if (count * 2 < p.size()) return {};
    // some of its points are enough to fit it; how well it fits all of them say
    constexpr size_t kEnough = 300;
    std::vector<size_t> some;
    std::vector<float> all_x, all_y, some_x, some_y;
    for (size_t i = 0; i < p.size(); i++) {
        all_x.push_back(float(p[i].x)), all_y.push_back(float(p[i].y));
        if (seen[i] && i % (1 + p.size() / kEnough) == 0) some.push_back(i), some_x.push_back(all_x.back()), some_y.push_back(all_y.back());
    }
    for (int bends = 1; bends <= 3; bends++) {
        const size_t n = size_t(2 * bends + 1);
        Line q(kPoints);
        // which of the points of `q` is the nearest one, and how far it is
        std::vector<int> at;
        std::vector<float> off;
        auto measure = [&](const std::vector<float>& px, const std::vector<float>& py) {
            const size_t count = px.size();
            at.assign(count, 0), off.assign(count, 1e18f);
            for (int k = 0; k < kPoints; k++) {
                const float qx = float(q[size_t(k)].x), qy = float(q[size_t(k)].y);
                const float *x = px.data(), *y = py.data();
                float* f = off.data();
                int* a = at.data();
                for (size_t i = 0; i < count; i++) {
                    const float d = (x[i] - qx) * (x[i] - qx) + (y[i] - qy) * (y[i] - qy);
                    a[i] = d < f[i] ? k : a[i];
                    f[i] = d < f[i] ? d : f[i];
                }
            }
        };
        std::vector<int> before;
        for (const size_t i : some) before.push_back(int(i * kPoints / p.size()));
        for (int round = 0; round < 12; round++) {
            std::vector<double> a(n * n), x(n), y(n);
            for (size_t i = 0; i < some.size(); i++) {
                const std::array<double, 7>& b = waves[size_t(before[i])];
                for (size_t r = 0; r < n; r++) {
                    for (size_t c = 0; c < n; c++) a[r * n + c] += b[r] * b[c];
                    x[r] += b[r] * p[some[i]].x, y[r] += b[r] * p[some[i]].y;
                }
            }
            if (!solve(a, x) || !solve(a, y)) return {};
            for (size_t k = 0; k < kPoints; k++) {
                q[k] = {};
                for (size_t c = 0; c < n; c++) q[k] = q[k] + Point{x[c], y[c]} * waves[k][c];
            }
            measure(some_x, some_y);
            if (at == before) break;
            before = at;
        }
        measure(all_x, all_y);
        double worst = 0, sum = 0;
        for (size_t i = 0; i < p.size(); i++)
            if (seen[i]) worst = std::max(worst, std::sqrt(double(off[i]))), sum += off[i];
        int left = 0;  // it bends one way only
        for (size_t k = 0; k < q.size(); k++) {
            const Point a = q[(k + 1) % q.size()] - q[k], b = q[(k + 2) % q.size()] - q[(k + 1) % q.size()];
            left += a.x * b.y - a.y * b.x > 0;
        }
        if (worst < most && std::sqrt(sum / double(count)) < usual && std::max(left, kPoints - left) > 0.97 * kPoints) return q;
    }
    return {};
}

// ---- polygons

// The box that `l` is, with its corners.
Line box(const Line& l) {
    const auto [a, b] = std::ranges::minmax(l, {}, &Point::x);
    const auto [c, d] = std::ranges::minmax(l, {}, &Point::y);
    const Line out{{a.x, c.y}, {b.x, c.y}, {b.x, d.y}, {a.x, d.y}};
    double area = 0;
    for (size_t i = 0; i < l.size(); i++) area += (l[i].x * l[(i + 1) % l.size()].y - l[i].y * l[(i + 1) % l.size()].x) / 2;
    // only its corners' last texels may be missing
    const double least = std::min(b.x - a.x, d.y - c.y);
    return least > 1.5 && (b.x - a.x) * (d.y - c.y) - std::abs(area) < (least > 4 ? 3.2 : 1.3) ? out : Line{};
}

double from_line(Point p, const Line& l) {
    double best = 1e18;
    for (size_t i = 0; i + 1 < l.size(); i++) {
        const Point v = l[i + 1] - l[i], g = p - l[i];
        const Point off = g - v * std::clamp(dot(g, v) / std::max(dot(v, v), 1e-9), 0.0, 1.0);
        best = std::min(best, dot(off, off));
    }
    return std::sqrt(best);
}

void split(const Line& l, size_t a, size_t b, double most, std::vector<size_t>& out);

// The few straight sides that the edge `l` has, as their corners; nothing: it has others.
Line polygon(const Line& l, double usual = 0.27) {
    constexpr double kStep = 0.35, kShortest = 3, kMost = 0.8, kAtCorner = 1.6, kStraight = 0.96, kLongest = 20, kLevel = 4.5 * std::numbers::pi / 180;
    Line p = even(l, kStep);
    // starts at the point farthest from the middle: that is a corner
    const Point m = middle(p);
    std::ranges::rotate(p, std::ranges::max_element(p, {}, [&](Point q) { return (q - m).length(); }));
    p.push_back(p[0]);
    const size_t across = size_t(std::ranges::max_element(p, {}, [&](Point q) { return (q - p[0]).length(); }) - p.begin());
    std::vector<size_t> at{0};
    split(p, 0, across, 0.85, at), split(p, across, p.size() - 1, 0.85, at);
    // the start and the point across may lie on a side
    for (bool again = true; again && at.size() > 4;) {
        again = false;
        for (size_t i = 1; i + 1 < at.size() && !again; i++) {
            std::vector<size_t> more;
            split(p, at[i - 1], at[i + 1], 0.85, more);
            if (more.size() == 1) at.erase(at.begin() + long(i)), again = true;
        }
    }
    // a side that bends a little is one
    for (bool again = true; again && at.size() > 4;) {
        again = false;
        for (size_t i = 1; i + 1 < at.size() && !again; i++) {
            const Point a = p[at[i]] - p[at[i - 1]], b = p[at[i + 1]] - p[at[i]];
            if (std::min(a.length(), b.length()) > kShortest && dot(a.unit(), b.unit()) > kStraight) at.erase(at.begin() + long(i)), again = true;
        }
    }
    if (at.size() > 9) return {};
    struct Side {
        Point on, along, from, to;
    };
    std::vector<Side> sides;
    double longest = 0;
    for (size_t i = 0; i + 1 < at.size(); i++) longest = std::max(longest, double(at[i + 1] - at[i]) * kStep);
    for (size_t i = 0; i + 1 < at.size(); i++) {
        if (double(at[i + 1] - at[i]) * kStep < std::max(kShortest, longest / 5)) continue;  // the blunt end of a tip
        const size_t cut = size_t(1 / kStep);
        const Line side(p.begin() + long(at[i] + cut), p.begin() + long(at[i + 1] - cut) + 1);
        const Point c = middle(side);
        double xx = 0, xy = 0, yy = 0;
        for (const Point& q : side) xx += (q.x - c.x) * (q.x - c.x), xy += (q.x - c.x) * (q.y - c.y), yy += (q.y - c.y) * (q.y - c.y);
        double turn = std::atan2(2 * xy, xx - yy) / 2;
        // nearly level or upright means just that
        if (const double level = std::round(turn / (std::numbers::pi / 2)) * (std::numbers::pi / 2); std::abs(turn - level) < kLevel) turn = level;
        sides.push_back({c, {std::cos(turn), std::sin(turn)}, p[at[i]], p[at[i + 1]]});
    }
    const size_t n = sides.size();
    if (n < 3 || n > 6) return {};
    Line out;
    for (size_t i = 0; i < n; i++) {
        const Side &a = sides[(i + n - 1) % n], &b = sides[i];
        const double d = a.along.x * b.along.y - a.along.y * b.along.x;
        if (std::abs(d) < 0.2) return {};
        const Point g = b.on - a.on;
        out.push_back(a.on + a.along * ((g.x * b.along.y - g.y * b.along.x) / d));
        // a sharp tip is farther out than its last texel
        if (std::min((out.back() - a.to).length(), (out.back() - b.from).length()) > 7) return {};
    }
    // a slanted bar is a line, not a polygon
    Line closed = out;
    double round = 0, area = 0;
    bool level = true;
    for (size_t i = 0; i < n; i++) {
        const Point a = out[i], b = out[(i + 1) % n], v = (b - a).unit();
        round += (b - a).length(), area += (a.x * b.y - a.y * b.x) / 2;
        level &= std::max(std::abs(v.x), std::abs(v.y)) > 0.999;
    }
    if (n > 3 && !level && round * round > kLongest * std::abs(area)) return {};
    closed.push_back(out[0]);
    double sum = 0;
    for (const Point& q : p) {
        const double off = from_line(q, closed);
        const bool corner = std::ranges::any_of(out, [&](Point c) { return (c - q).length() < 4; });
        if (off > (corner ? (n > 4 ? kMost : kAtCorner) : kMost)) return {};
        sum += corner ? 0 : off * off;
    }
    return std::sqrt(sum / double(p.size())) < usual ? out : Line{};
}

Line wider(const Line& l, double by) {
    const Point m = middle(l);
    Line out;
    double outwards = 0;
    for (size_t i = 0; i < l.size(); i++) {
        const Point d = (l[(i + 1) % l.size()] - l[(i + l.size() - 1) % l.size()]).unit();
        out.push_back({d.y, -d.x});
        outwards += dot(l[i] - m, out.back());
    }
    for (size_t i = 0; i < l.size(); i++) out[i] = l[i] + out[i] * (outwards < 0 ? -by : by);
    return out;
}

// The oval `o` made evenly wider, if that is what `l` is.
Line border(const Line& l, const Line& o) {
    if (area_of_box(l) < area_of_box(o) * 0.95) return {};
    const double by = median(gaps(l, o));
    if (by > 5) return {};
    const Line w = wider(o, by);
    for (std::vector<double> g : {gaps(l, w), gaps(w, l)}) {
        std::ranges::sort(g);
        if (g[g.size() * 95 / 100] > 1.1) return {};
    }
    return w;
}

// The polygon `p` with each side moved outwards, if that is what `l` is.
Line border_of_polygon(const Line& l, const Line& p) {
    const size_t n = p.size();
    const Line edge = even(l, 0.35);
    double area = 0;
    for (size_t i = 0; i < n; i++) area += p[i].x * p[(i + 1) % n].y - p[i].y * p[(i + 1) % n].x;
    std::vector<std::pair<Point, Point>> sides;
    for (size_t i = 0; i < n; i++) {
        const Point a = p[i], along = (p[(i + 1) % n] - a).unit(), out = Point{along.y, -along.x} * (area > 0 ? 1.0 : -1.0);
        const double length = (p[(i + 1) % n] - a).length();
        std::vector<double> far;
        for (const Point& q : edge)
            if (const double at = dot(q - a, along); at > 0.15 * length && at < 0.85 * length && dot(q - a, out) > 0) far.push_back(dot(q - a, out));
        if (far.size() < 4) return {};
        sides.push_back({a + out * median(far), along});
    }
    Line wide;
    for (size_t i = 0; i < n; i++) {
        const auto &[a, u] = sides[(i + n - 1) % n];
        const auto &[b, v] = sides[i];
        const double d = u.x * v.y - u.y * v.x;
        if (std::abs(d) < 0.2) return {};
        const Point g = b - a;
        wide.push_back(a + u * ((g.x * v.y - g.y * v.x) / d));
        if ((wide.back() - p[i]).length() > 16) return {};
    }
    Line closed = wide;
    closed.push_back(wide[0]);
    std::vector<double> off;
    for (const Point& q : edge) off.push_back(from_line(q, closed));
    std::ranges::sort(off);
    return off[off.size() * 85 / 100] < 0.9 && off.back() < 2.5 ? wide : Line{};
}

// ---- lines

// A smooth line through points.
// A point of a line, as a mixture of those that the line goes through.
struct Mixed {
    std::array<size_t, 4> of{};
    std::array<double, 4> much{};
};
std::vector<Mixed> along(size_t count) {
    constexpr int kSteps = 6;
    std::vector<Mixed> out;
    if (count < 3) {
        for (size_t i = 0; i < count; i++) out.push_back({{i}, {1}});
        return out;
    }
    for (size_t i = 0; i + 1 < count; i++)
        for (int k = 0; k < kSteps; k++) {
            const double t = double(k) / kSteps, t2 = t * t, t3 = t2 * t;
            double a = (2 * t2 - t - t3) / 2, b = (2 - 5 * t2 + 3 * t3) / 2, c = (t + 4 * t2 - 3 * t3) / 2, d = (t3 - t2) / 2;
            // before the first one and after the last one it goes straight on
            if (!i) b += 2 * a, c -= a, a = 0;
            if (i + 2 == count) c += 2 * d, b -= d, d = 0;
            out.push_back({{i ? i - 1 : 0, i, i + 1, std::min(i + 2, count - 1)}, {a, b, c, d}});
        }
    out.push_back({{count - 1}, {1}});
    return out;
}

Line through(const Line& l) {
    Line out;
    for (const Mixed& m : along(l.size())) {
        Point p;
        for (size_t c = 0; c < 4; c++) p = p + l[m.of[c]] * m.much[c];
        out.push_back(p);
    }
    return out;
}

struct Stroke {
    Line by;  // it goes smoothly through these
    Line points() const { return through(by); }
};
struct Strokes {
    std::vector<Stroke> lines;
    double half = 0;  // of their width
};

// How far each texel is from the nearest one that is off.
Field depth(const Field& on) {
    Field out(on.w, on.h);
    auto pass = [](std::vector<double>& f) {  // Felzenszwalb and Huttenlocher, "Distance Transforms of Sampled Functions"
        const int n = int(f.size());
        std::vector<int> v(f.size());
        std::vector<double> z(f.size() + 1), d(f.size());
        int k = 0;
        z[0] = -1e18, z[1] = 1e18;
        for (int q = 1; q < n; q++) {
            double s;
            while (s = ((f[size_t(q)] + double(q) * q) - (f[size_t(v[size_t(k)])] + double(v[size_t(k)]) * v[size_t(k)])) / (2.0 * q - 2.0 * v[size_t(k)]), k > 0 && s <= z[size_t(k)]) k--;
            v[size_t(++k)] = q, z[size_t(k)] = s, z[size_t(k) + 1] = 1e18;
        }
        k = 0;
        for (int q = 0; q < n; q++) {
            while (z[size_t(k) + 1] < q) k++;
            d[size_t(q)] = double(q - v[size_t(k)]) * (q - v[size_t(k)]) + f[size_t(v[size_t(k)])];
        }
        f = d;
    };
    std::vector<double> all(on.v.size());
    for (size_t i = 0; i < all.size(); i++) all[i] = on.v[i] > 0.5f ? 1e9 : 0;
    std::vector<double> row(size_t(on.w), 0.0), column(size_t(on.h), 0.0);
    for (int x = 0; x < on.w; x++) {
        for (int y = 0; y < on.h; y++) column[size_t(y)] = all[size_t(y) * on.w + x];
        pass(column);
        for (int y = 0; y < on.h; y++) all[size_t(y) * on.w + x] = column[size_t(y)];
    }
    for (int y = 0; y < on.h; y++) {
        for (int x = 0; x < on.w; x++) row[size_t(x)] = all[size_t(y) * on.w + x];
        pass(row);
        for (int x = 0; x < on.w; x++) out(x, y) = float(std::sqrt(row[size_t(x)]));
    }
    return out;
}

// Zhang and Suen, "A fast parallel algorithm for thinning digital patterns": only the middle of the lines is left.
void thin(Field& f) {
    // only a texel beside an empty one can go
    std::vector<int> border;
    std::vector<uint8_t> listed(f.v.size());
    auto around = [&](int i, auto&& what) {
        const int x = i % f.w, y = i / f.w;
        for (int v = std::max(y - 1, 0); v <= std::min(y + 1, f.h - 1); v++)
            for (int u = std::max(x - 1, 0); u <= std::min(x + 1, f.w - 1); u++) what(v * f.w + u);
    };
    auto list = [&](int i) {
        if (f.v[size_t(i)] > 0.5f && !listed[size_t(i)]) listed[size_t(i)] = 1, border.push_back(i);
    };
    for (int i = 0; i < int(f.v.size()); i++) {
        const int x = i % f.w, y = i / f.w;
        if (!x || !y || x + 1 == f.w || y + 1 == f.h) list(i);
        if (f.v[size_t(i)] < 0.5f) around(i, list);
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (int half = 0; half < 2; half++) {
            std::vector<int> off;
            for (const int i : border) {
                const int x = i % f.w, y = i / f.w;
                const bool n[8] = {f.at(x, y - 1) > 0.5f, f.at(x + 1, y - 1) > 0.5f, f.at(x + 1, y) > 0.5f, f.at(x + 1, y + 1) > 0.5f,
                                   f.at(x, y + 1) > 0.5f, f.at(x - 1, y + 1) > 0.5f, f.at(x - 1, y) > 0.5f, f.at(x - 1, y - 1) > 0.5f};
                int count = 0, starts = 0;
                for (int k = 0; k < 8; k++) count += n[k], starts += !n[k] && n[(k + 1) % 8];
                const bool ends = half ? !(n[0] && n[2] && n[6]) && !(n[0] && n[4] && n[6]) : !(n[0] && n[2] && n[4]) && !(n[2] && n[4] && n[6]);
                if (count >= 2 && count <= 6 && starts == 1 && ends) off.push_back(i);
            }
            for (const int i : off) f.v[size_t(i)] = 0;
            std::erase_if(border, [&](int i) { return f.v[size_t(i)] < 0.5f; });
            for (const int i : off) around(i, list);
            changed |= !off.empty();
        }
    }
    // the corner of a step is no fork
    for (int y = 0; y < f.h; y++)
        for (int x = 0; x < f.w; x++)
            for (const auto& [a, b] : {std::pair{1, 1}, {1, -1}, {-1, 1}, {-1, -1}})
                if (f(x, y) > 0.5f && f.at(x, y + a) > 0.5f && f.at(x + b, y) > 0.5f && f.at(x - b, y - a) < 0.5f && f.at(x, y - a) < 0.5f && f.at(x - b, y) < 0.5f) f(x, y) = 0;
}

struct Way {
    int from, to;  // nodes
    Line l;
};

// Thin lines as ways between the places where they end or meet.
std::vector<Way> ways(const Field& f, std::vector<Point>& nodes) {
    auto beside = [&](int i) {
        std::vector<int> out;
        const int x = i % f.w, y = i / f.w;
        for (int v = y - 1; v <= y + 1; v++)
            for (int u = x - 1; u <= x + 1; u++)
                if ((u != x || v != y) && f.at(u, v) > 0.5f) out.push_back(v * f.w + u);
        return out;
    };
    auto place = [&](int i) { return Point{(i % f.w + 0.5) / kFiner, (i / f.w + 0.5) / kFiner}; };
    std::vector<uint8_t> ends(f.v.size());
    for (size_t i = 0; i < f.v.size(); i++) ends[i] = f.v[i] > 0.5f && beside(int(i)).size() != 2;
    std::vector<int> node;
    const int count = parts(ends, f.w, f.h, node);
    nodes.assign(size_t(count), {});
    std::vector<int> texels(nodes.size());
    for (size_t i = 0; i < ends.size(); i++)
        if (node[i]) nodes[size_t(node[i] - 1)] = nodes[size_t(node[i] - 1)] + place(int(i)), texels[size_t(node[i] - 1)]++;
    for (size_t i = 0; i < nodes.size(); i++) nodes[i] = nodes[i] * (1.0 / texels[i]);
    std::vector<Way> out;
    std::set<std::pair<int, int>> done;
    for (int p = 0; p < int(ends.size()); p++) {
        if (!ends[size_t(p)]) continue;
        for (const int q : beside(p)) {
            if (node[size_t(q)] || done.contains({p, q})) continue;
            std::vector<int> w{p, q};
            while (!node[size_t(w.back())]) {
                int next = -1;
                for (const int r : beside(w.back()))
                    if (std::find(w.end() - std::min<long>(3, long(w.size())), w.end(), r) == w.end() && (next < 0 || node[size_t(r)])) next = r;
                if (next < 0) break;
                w.push_back(next);
            }
            if (!node[size_t(w.back())]) continue;
            done.insert({w.back(), w[w.size() - 2]});
            Way way{node[size_t(p)] - 1, node[size_t(w.back())] - 1, {}};
            for (const int i : w) way.l.push_back(place(i));
            out.push_back(std::move(way));
        }
    }
    return out;
}

// Where a line has to turn so that straight pieces are nowhere farther than `most` from it.
void split(const Line& l, size_t a, size_t b, double most, std::vector<size_t>& out) {
    size_t worst = a;
    double far = 0;
    const Point v = l[b] - l[a];
    for (size_t i = a + 1; i < b; i++) {
        const Point g = l[i] - l[a];
        const double off = v.length() > 1e-6 ? std::abs(g.x * v.y - g.y * v.x) / v.length() : g.length();
        if (off > far) far = off, worst = i;
    }
    if (far < most) return out.push_back(b);
    split(l, a, worst, most, out), split(l, worst, b, most, out);
}

// The corners of a line. A tip is round there: the directions are taken from a little away from it.
std::vector<size_t> corners(const Line& l, double half) {
    constexpr double kCorner = 58 * std::numbers::pi / 180;
    std::vector<double> way{0};
    for (size_t i = 1; i < l.size(); i++) way.push_back(way.back() + (l[i] - l[i - 1]).length());
    auto at = [&](double x) { return l[std::min(size_t(std::ranges::lower_bound(way, std::clamp(x, 0.0, way.back())) - way.begin()), l.size() - 1)]; };
    std::vector<std::pair<double, size_t>> turns;
    for (size_t i = 0; i < l.size(); i++) {
        if (way[i] < 1.6 * half || way[i] > way.back() - 1.6 * half) continue;
        const Point a = at(way[i] - 0.7 * half) - at(way[i] - 2.6 * half), b = at(way[i] + 2.6 * half) - at(way[i] + 0.7 * half);
        turns.push_back({std::acos(std::clamp(dot(a.unit(), b.unit()), -1.0, 1.0)), i});
    }
    std::ranges::sort(turns, std::greater{});
    std::vector<size_t> out{0};
    for (const auto& [turn, i] : turns)
        if (turn > kCorner && std::ranges::all_of(out, [&](size_t j) { return std::abs(way[i] - way[j]) > 1.6 * half; })) out.push_back(i);
    out.push_back(l.size() - 1);
    std::ranges::sort(out);
    return out;
}

struct Side {
    Point from, to;
};
// The nearest side for each of the points whose places are `x` and `y`, and how far it is: a plain loop over floats, which the
// compiler makes work on several at once.
void nearest(const std::vector<float>& x, const std::vector<float>& y, const std::vector<Side>& sides, std::vector<float>& far, std::vector<int>& which) {
    const size_t n = x.size();
    far.assign(n, 1e18f), which.assign(n, 0);
    const float *px = x.data(), *py = y.data();
    float* f = far.data();
    int* w = which.data();
    for (size_t i = 0; i < sides.size(); i++) {
        const Point go = sides[i].to - sides[i].from;
        const float ax = float(sides[i].from.x), ay = float(sides[i].from.y), vx = float(go.x), vy = float(go.y), part = 1 / std::max(vx * vx + vy * vy, 1e-9f);
        for (size_t k = 0; k < n; k++) {
            const float gx = px[k] - ax, gy = py[k] - ay, along = (gx * vx + gy * vy) * part;
            const float t = along < 0 ? 0 : along > 1 ? 1 : along, dx = gx - vx * t, dy = gy - vy * t, d = dx * dx + dy * dy;
            w[k] = d < f[k] ? int(i) : w[k];
            f[k] = d < f[k] ? d : f[k];
        }
    }
    for (size_t k = 0; k < n; k++) f[k] = std::sqrt(f[k]);
}

// Lines of one width with round ends that cover as much of each texel as `f` says; nothing: it is something else.
std::optional<Strokes> strokes(const Field& f, double fits = 0.3) {
    constexpr size_t kMostNumbers = 60;
    constexpr double kPrice = 0.01;  // a drawing with fewer bends may fit a little less
    constexpr size_t kMostLines = 9;
    constexpr int kLost = 50;
    Field on(f.w * kFiner, f.h * kFiner);
    double area = 0;
    for (int y = 0; y < on.h; y++)
        for (int x = 0; x < on.w; x++) {
            const double px = (x + 0.5) / kFiner - 0.5, py = (y + 0.5) / kFiner - 0.5;
            const int u = int(std::floor(px)), v = int(std::floor(py));
            const double a = px - u, b = py - v;
            on(x, y) = (1 - b) * ((1 - a) * f.at(u, v) + a * f.at(u + 1, v)) + b * ((1 - a) * f.at(u, v + 1) + a * f.at(u + 1, v + 1)) > 0.5;
            area += on(x, y);
        }
    if (area < 4 * kFiner * kFiner) return {};
    const Field deep = depth(on);
    thin(on);
    std::vector<double> widths;
    for (size_t i = 0; i < on.v.size(); i++)
        if (on.v[i] > 0.5f) widths.push_back(deep.v[i] / kFiner);
    const double half = median(widths);
    if (half < 0.4 || double(widths.size()) / kFiner < 3.2 * half) return {};
    // a line is as wide everywhere; a filled place is not
    if (double(std::ranges::count_if(widths, [&](double v) { return std::abs(v - half) < 0.22 * half + 0.15; })) < 0.68 * double(widths.size())) return {};
    std::vector<Point> found;
    std::vector<Way> all = ways(on, found);
    std::vector<int> meet(found.size());
    for (const Way& w : all) meet[size_t(w.from)]++, meet[size_t(w.to)]++;
    std::erase_if(all, [&](const Way& w) {  // twigs that the thinning leaves
        const auto [few, many] = std::minmax(meet[size_t(w.from)], meet[size_t(w.to)]);
        return few == 1 && many > 2 && double(w.l.size()) / kFiner < 2.1 * half;
    });
    for (size_t node = 0; node < found.size(); node++) {  // where a twig was, the line goes on
        std::vector<size_t> here;
        for (size_t i = 0; i < all.size(); i++)
            for (const int end : {all[i].from, all[i].to})
                if (end == int(node)) here.push_back(i);
        if (here.size() != 2 || here[0] == here[1]) continue;
        Way &a = all[here[0]], &b = all[here[1]];
        if (a.to != int(node)) std::swap(a.from, a.to), std::ranges::reverse(a.l);
        if (b.from != int(node)) std::swap(b.from, b.to), std::ranges::reverse(b.l);
        a.l.insert(a.l.end(), b.l.begin(), b.l.end()), a.to = b.to;
        all.erase(all.begin() + long(here[1]));
    }
    if (all.empty() || all.size() > kMostLines) return {};

    // the texels at the edge tell how well lines fit
    std::vector<float> where_x, where_y, wanted;
    int edge = 0, sides = 0;
    for (int y = 0; y < f.h; y++)
        for (int x = 0; x < f.w; x++) {
            float low = 1, high = 0;
            for (int v = y - 2; v <= y + 2; v++)
                for (int u = x - 2; u <= x + 2; u++) low = std::min(low, f.at(u, v)), high = std::max(high, f.at(u, v));
            if (high - low < 0.02f) continue;
            where_x.push_back(float(x) + 0.5f), where_y.push_back(float(y) + 0.5f), wanted.push_back(f(x, y));
            edge += f(x, y) > 0.02f && f(x, y) < 0.98f;
            const bool on = f(x, y) > 0.5f;
            sides += on != (f.at(x - 1, y) > 0.5f) || on != (f.at(x + 1, y) > 0.5f) || on != (f.at(x, y - 1) > 0.5f) || on != (f.at(x, y + 1) > 0.5f);
        }
    if (edge * 4 < sides) edge = sides;  // whole texels only
    struct Link {
        int from, to;
        Line between;  // where it goes from one to the other
    };
    std::optional<Strokes> best;
    double least = 1e9;
    // the simplest that fits is taken: more bends would follow the texels
    const double good = edge == sides ? 0.24 : 0.26;
    constexpr int kWave = 7;  // so many corners in one line are the bends of a wave
    enum class Try { Corners, Straight };
    bool bent = true;
    for (const auto& [how, bends] : {std::pair{Try::Corners, 0}, {Try::Corners, 1}, {Try::Corners, 2}, {Try::Corners, 3}, {Try::Corners, 7}, {Try::Straight, 0}}) {
        if (how == Try::Corners && !bent) continue;  // it has straight lines only: they have been tried
        std::vector<Point> nodes = found;
        std::vector<Link> links;
        for (const Way& w : all) {
            std::vector<size_t> cuts{0};
            if (how == Try::Straight) split(w.l, 0, w.l.size() - 1, 1.1, cuts);
            else if (cuts = corners(w.l, half); cuts.size() > kWave + 1) cuts = {0, w.l.size() - 1};
            int from = w.from;
            for (size_t k = 1; k < cuts.size(); k++) {
                const int to = k + 1 == cuts.size() ? w.to : int(nodes.size());
                if (to == int(nodes.size())) nodes.push_back(w.l[cuts[k]]);
                std::vector<size_t> pieces;
                split(w.l, cuts[k - 1], cuts[k], std::max(0.75, half / 2), pieces);
                links.push_back({from, to, {}});
                for (int i = 1; i <= bends && pieces.size() > 1; i++) links.back().between.push_back(w.l[cuts[k - 1] + (cuts[k] - cuts[k - 1]) * size_t(i) / size_t(bends + 1)]);
                from = to;
            }
        }
        if (how == Try::Corners && bends == 1) bent = std::ranges::any_of(links, [](const Link& l) { return !l.between.empty(); });
        if (how == Try::Corners && !bent) continue;
        // two that are nearer than the width are one
        const double near = half * (how == Try::Straight ? 1 : 1.7);
        while (links.size() > 1) {
            const auto l = std::ranges::find_if(links, [&](const Link& e) { return e.from != e.to && (nodes[size_t(e.from)] - nodes[size_t(e.to)]).length() < near; });
            if (l == links.end()) break;
            const int a = l->from, b = l->to;
            nodes[size_t(a)] = (nodes[size_t(a)] + nodes[size_t(b)]) * 0.5;
            links.erase(l);
            for (Link& e : links) e.from = e.from == b ? a : e.from, e.to = e.to == b ? a : e.to;
        }
        if (links.size() > kMostLines) continue;
        std::vector<int> number(nodes.size(), -1);
        std::vector<double> v;
        auto put = [&](Point p) { v.push_back(p.x), v.push_back(p.y); };
        for (const Link& e : links)
            for (const int n : {e.from, e.to})
                if (number[size_t(n)] < 0) number[size_t(n)] = int(v.size()), put(nodes[size_t(n)]);
        double price = double(v.size());
        std::vector<int> handles;
        for (const Link& e : links) {
            handles.push_back(int(v.size()));
            for (const Point& p : e.between) put(p), price++;
        }
        v.push_back(half);
        const size_t n = v.size(), m = wanted.size();
        if (n > kMostNumbers) continue;
        // least squares after Levenberg and Marquardt: moves nodes, handles and the width
        auto line = [&](const std::vector<double>& v, size_t i) {
            auto get = [&](int k) { return Point{v[size_t(k)], v[size_t(k) + 1]}; };
            const Link& e = links[i];
            Stroke l{{get(number[size_t(e.from)])}};
            for (size_t k = 0; k < e.between.size(); k++) l.by.push_back(get(handles[i] + 2 * int(k)));
            l.by.push_back(get(number[size_t(e.to)]));
            return l;
        };
        // where the numbers of the points that line i goes through are
        std::vector<std::vector<size_t>> places(links.size());
        std::vector<std::vector<Mixed>> mixed(links.size());
        for (size_t i = 0; i < links.size(); i++) {
            places[i].push_back(size_t(number[size_t(links[i].from)]));
            for (size_t k = 0; k < links[i].between.size(); k++) places[i].push_back(size_t(handles[i]) + 2 * k);
            places[i].push_back(size_t(number[size_t(links[i].to)]));
            mixed[i] = along(places[i].size());
        }
        struct Fit {
            std::vector<double> v;
            std::vector<Side> sides;
            std::vector<std::pair<size_t, size_t>> of;  // each side's line, and its number there
            std::vector<float> far, error;              // for each texel at the edge
            std::vector<int> side;                      // the nearest one
            double all = 0;
        };
        auto fit = [&](std::vector<double> v) {
            Fit t;
            for (size_t i = 0; i < links.size(); i++) {
                const Line l = line(v, i).points();
                for (size_t k = 0; k + 1 < l.size(); k++) t.sides.push_back({l[k], l[k + 1]}), t.of.push_back({i, k});
            }
            nearest(where_x, where_y, t.sides, t.far, t.side);
            t.error.resize(m);
            for (size_t k = 0; k < m; k++) t.error[k] = std::clamp(float(v.back()) - t.far[k] + 0.5f, 0.0f, 1.0f) - wanted[k], t.all += double(t.error[k]) * t.error[k];
            t.v = std::move(v);
            return t;
        };
        Fit now = fit(v);
        double damp = 0.05;
        for (int round = 0; round < 25 && damp < 1e4; round++) {
            if (round == 5 && std::sqrt(now.all / std::max(edge, 1)) > 3 * fits) break;  // far from it
            std::vector<double> a(n * n), b(n);
            for (size_t k = 0; k < m; k++) {
                // one that is wholly inside or outside stays so
                const double covered = now.v.back() - now.far[k] + 0.5;
                if (covered < -0.05 || covered > 1.05) continue;
                // the distance changes as the nearest point of the line moves towards the texel
                const auto [i, first] = now.of[size_t(now.side[k])];
                const Side& s = now.sides[size_t(now.side[k])];
                const Point p{where_x[k], where_y[k]}, go = s.to - s.from;
                const double part = std::clamp(dot(p - s.from, go) / std::max(dot(go, go), 1e-9), 0.0, 1.0);
                const Point off = p - (s.from + go * part), to = off * (1 / std::max(off.length(), 1e-6));
                std::array<std::pair<size_t, double>, 17> by;
                size_t count = 0;
                for (const auto& [end, share] : {std::pair{first, 1 - part}, {first + 1, part}})
                    for (size_t c = 0; c < 4; c++) {
                        const Mixed& at = mixed[i][end];
                        if (at.much[c] == 0) continue;
                        const size_t place = places[i][at.of[c]];
                        by[count++] = {place, to.x * at.much[c] * share}, by[count++] = {place + 1, to.y * at.much[c] * share};
                    }
                by[count++] = {n - 1, 1};
                for (size_t r = 0; r < count; r++) {
                    for (size_t c = 0; c < count; c++) a[by[r].first * n + by[c].first] += by[r].second * by[c].second;
                    b[by[r].first] -= by[r].second * now.error[k];
                }
            }
            for (size_t r = 0; r < n; r++) a[r * n + r] += damp * (a[r * n + r] + 0.05);
            if (!solve(a, b)) break;
            for (size_t p = 0; p < n; p++) b[p] += now.v[p];
            Fit then = fit(std::move(b));
            if (then.all < now.all) {
                const bool done = now.all - then.all < 0.01 * now.all;
                now = std::move(then), damp *= 0.4;
                if (done) break;
            } else damp *= 4;
        }
        v = now.v;
        std::vector<float>& error = now.error;
        // lines that leave a corner out, or stick out of a filled shape, are none, however well the rest fits
        const auto lost = std::ranges::count_if(error, [](float e) { return std::abs(e) > 0.65f; });
        const bool shaped = lost > std::max(1, edge / kLost);
        // a few texels may be faults of the packing
        for (float& e : error) e *= e;
        std::ranges::sort(error);
        const double off = std::sqrt(std::accumulate(error.begin(), error.end() - long(0.06 * edge), 0.0) / std::max(edge, 1));
        if (!shaped && off < fits && off + kPrice * price < least && v.back() > 0.3) {
            least = off + kPrice * price;
            best.emplace();
            best->half = v.back();
            for (size_t i = 0; i < links.size(); i++) best->lines.push_back(line(v, i));
        }
        if (best && !shaped && off < good) break;
    }
    return best;
}

// ---- painting

std::vector<uint8_t> cover_of(const Line& l, int w, int h) {
    std::vector<std::array<float, 2>> c;
    for (const Point& p : l) c.push_back({float(p.x), float(p.y)});
    return filled(c, w, h);
}

std::vector<uint8_t> cover_of(const Line& l, double half, int w, int h) {
    std::vector<uint8_t> out(size_t(w) * h * kTimes * kTimes);
    const auto [x0, x1] = std::ranges::minmax(l, {}, &Point::x);
    const auto [y0, y1] = std::ranges::minmax(l, {}, &Point::y);
    auto from = [&](double v, int most) { return std::clamp(int((v - half - 1) * kTimes), 0, most * kTimes); };
    auto to = [&](double v, int most) { return std::clamp(int((v + half + 1) * kTimes) + 1, 0, most * kTimes); };
    for (int y = from(y0.y, h); y < to(y1.y, h); y++)
        for (int x = from(x0.x, w); x < to(x1.x, w); x++)
            out[size_t(y) * w * kTimes + x] = uint8_t(std::lround(255 * std::clamp((half - from_line({(x + 0.5) / kTimes, (y + 0.5) / kTimes}, l)) * kTimes + 0.5, 0.0, 1.0)));
    return out;
}

void join(std::vector<uint8_t>& to, const std::vector<uint8_t>& other) {
    if (to.empty()) to = other;
    else std::ranges::transform(to, other, to.begin(), [](uint8_t a, uint8_t b) { return std::max(a, b); });
}
void cut(std::vector<uint8_t>& to, const std::vector<uint8_t>& other) {
    std::ranges::transform(to, other, to.begin(), [](uint8_t a, uint8_t b) { return std::min(a, b); });
}
double sum(const std::vector<uint8_t>& c) { return std::accumulate(c.begin(), c.end(), 0.0); }

Line hull(Line p) {
    std::ranges::sort(p, [](Point a, Point b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    Line out;
    for (int side = 0; side < 2; side++) {
        const size_t start = out.size();
        for (const Point& q : p) {
            while (out.size() >= start + 2) {
                const Point a = out.back() - out[out.size() - 2], b = q - out.back();
                if (a.x * b.y - a.y * b.x > 0) break;
                out.pop_back();
            }
            out.push_back(q);
        }
        out.pop_back();
        std::ranges::reverse(p);
    }
    return out;
}

// What `value` says of each texel, with room round it: the drawing goes on behind its edge, up to the last texel.
template <class F>
Field padded(int w, int h, F&& value) {
    Field f(w + 2 * kPad, h + 2 * kPad);
    for (int y = 1; y + 1 < f.h; y++)
        for (int x = 1; x + 1 < f.w; x++) f(x, y) = value(std::clamp(y - kPad, 0, h - 1) * w + std::clamp(x - kPad, 0, w - 1));
    return f;
}

Line moved(Line l) {
    for (Point& p : l) p = p - Point{kPad, kPad};
    return l;
}

Line operator+(Line a, const Line& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

// The cover of the lines `s` made evenly wider, if their edge is then `l`.
std::vector<uint8_t> border(const Line& l, const Strokes& s, int w, int h) {
    std::vector<Line> lines;
    for (const Stroke& one : s.lines) lines.push_back(moved(one.points()));
    auto nearest = [&](Point p) { return std::ranges::min(lines | std::views::transform([&](const Line& one) { return from_line(p, one); })); };
    std::vector<double> far;
    for (const Point& p : even(l, 0.35)) far.push_back(nearest(p));
    const double half = median(far);
    if (half < s.half * 0.95 || half > s.half + 5) return {};
    std::ranges::sort(far);
    if (far[far.size() / 20] < half - 1 || far[far.size() * 95 / 100] > half + 1.2) return {};
    // and all of them are in it
    const auto [x0, x1] = std::ranges::minmax(l, {}, &Point::x);
    const auto [y0, y1] = std::ranges::minmax(l, {}, &Point::y);
    for (const Line& one : lines)
        for (const Point& p : one)
            if (p.x < x0.x || p.x > x1.x || p.y < y0.y || p.y > y1.y) return {};
    std::vector<uint8_t> out;
    for (const Line& one : lines) join(out, cover_of(one, half, w, h));
    return out;
}

// The cover of a drawing whose edge is simple shapes, or a border round one of `inner`, `lines` or `polygons`; otherwise
// nothing.
std::vector<uint8_t> edge_of(const std::vector<uint8_t>& drawn, int w, int h, const std::vector<Line>& inner, const std::vector<Strokes>& lines, const std::vector<Line>& polygons) {
    // it has whole texels only, so that more is off
    constexpr double kMost = 0.8, kUsual = 0.36, kLines = 0.27;
    const Field f = padded(w, h, [&](int i) { return float(drawn[size_t(i)]); });
    const std::vector<Line> edges = contours(f);
    if (edges.size() > kMostParts) return {};
    const size_t wide = size_t(w) * kTimes;
    std::vector<uint8_t> out, holes;
    for (const Line& l : edges) {
        const Line e = moved(l);
        Line q;
        for (size_t i = 0; i < inner.size() && q.empty(); i++) q = border(e, inner[i]);
        std::vector<uint8_t> round;
        for (size_t i = 0; i < lines.size() && q.empty() && round.empty(); i++) round = border(e, lines[i], w, h);
        if (!round.empty()) {
            // what they enclose is drawn, too
            for (size_t i = 0; i < round.size(); i++) {
                const int x = int(i % wide) / kTimes, y = int(i / wide) / kTimes;
                bool inside = true;
                for (int v = y - 1; v <= y + 1 && inside; v++)
                    for (int u = x - 1; u <= x + 1 && inside; u++) inside = u >= 0 && v >= 0 && u < w && v < h && drawn[size_t(v) * w + u];
                if (inside) round[i] = 255;
            }
            join(out, round);
            continue;
        }
        if (q.empty()) q = box(e);
        if (q.empty()) q = oval(e, {}, kMost, kUsual);
        if (q.empty()) {
            q = polygon(e, kUsual);
            for (size_t i = 0; i < polygons.size() && q.empty(); i++) q = border_of_polygon(e, polygons[i]);
            // a tip that would be cut off by the end of the picture stays inside
            const Point m = q.empty() ? Point{} : middle(q);
            const auto [x0, x1] = std::ranges::minmax(e, {}, &Point::x);
            const auto [y0, y1] = std::ranges::minmax(e, {}, &Point::y);
            for (Point& p : q) {
                double most = 1;
                if (x0.x > 0 && p.x < 0) most = std::min(most, m.x / (m.x - p.x));
                if (y0.y > 0 && p.y < 0) most = std::min(most, m.y / (m.y - p.y));
                if (x1.x < w && p.x > w) most = std::min(most, (w - m.x) / (p.x - m.x));
                if (y1.y < h && p.y > h) most = std::min(most, (h - m.y) / (p.y - m.y));
                p = m + (p - m) * most;
            }
        }
        if (q.empty()) {
            const std::optional<Strokes> s = w * h > kLargest ? std::nullopt : strokes(f, kLines);
            if (!s) return {};
            out.clear();
            for (const Stroke& line : s->lines) join(out, cover_of(moved(line.points()), s->half, w, h));
            return out;
        }
        std::vector<uint8_t> cover = cover_of(q, w, h);
        double inside = 0;
        for (size_t i = 0; i < cover.size(); i++) inside += (drawn[i / wide / kTimes * size_t(w) + i % wide / kTimes] ? 1 : -1) * double(cover[i]);
        std::vector<uint8_t>& to = inside > 0 ? out : holes;
        join(to, cover);
    }
    if (!holes.empty() && !out.empty()) {
        for (uint8_t& v : holes) v = uint8_t(255 - v);
        cut(out, holes);
    }
    return out;
}

Line circle(Point middle, double across, double down) {
    Line out;
    for (int i = 0; i < 96; i++) out.push_back({middle.x + across * std::cos(i * std::numbers::pi / 48), middle.y + down * std::sin(i * std::numbers::pi / 48)});
    return out;
}

// Drawings whose texels don't tell enough: what they are, in texels.
struct Known {
    struct Shape {
        double half;  // of a line's width; 0: filled
        Line line;
        Point from;  // a texel that has its colour
    };
    uint64_t texture;
    Point ground;  // a texel that has the colour below all others
    std::vector<Shape> shapes, edge;
};
const std::vector<Known>& known() {
    static const std::vector<Known> all = [] {
        const Point dark{22, 5}, red{22, 14}, ink{20, 26}, white{20, 22};
        const std::vector<Known::Shape> block{{0, {{0, 0}, {31, 0}, {0, 31}}, {2, 2}}, {0, {{5, 5}, {25.4, 5}, {25.4, 25.4}, {5, 25.4}}, {12, 12}}};
        const Line finger = through({{5, 37.5}, {6.4, 33.2}, {9, 27.6}, {13, 20}, {18, 13.2}, {23.6, 8.4}, {29, 6.1}, {33.4, 6.4}, {35.5, 9.6}, {35.4, 15}, {33.6, 21.6}, {30.2, 29.4}, {25.8, 36.4}, {20.4, 43.2}, {15.4, 47.8}, {10.6, 49.8}, {6.8, 48.6}, {5.1, 44.8}, {5, 37.5}});
        return std::vector<Known>{
            // a/n_koburon- 4: a round nose, two bent lines, a lip; the red lies inside
            {0x621cad47d84b1c50,
             {0, 0},
             {{0, circle({22.4, 5}, 5.9, 2.7), dark},
              {1.35, through({{3.1, 9.6}, {4.2, 12.4}, {7, 14.6}, {11, 15.5}, {15.5, 14.8}, {19.6, 12.2}, {22.4, 7.5}}), dark},
              {1.35, through({{45.2, 9.6}, {44.1, 12.4}, {41, 14.6}, {36, 15.5}, {30, 14.8}, {25.2, 12.2}, {22.4, 7.5}}), dark},
              {0, through({{12, 15.8}, {16.5, 20}, {23.2, 21.4}, {29.9, 20}, {34.4, 15.8}}) + Line{{28, 13.6}, {22.4, 10}, {17.2, 13.6}}, dark},
              {0, through({{22.4, 11.6}, {20.6, 14.2}, {16.6, 16.6}}) + through({{16.6, 16.6}, {19.4, 18.3}, {22.4, 18.8}, {25.4, 18.3}, {28.2, 16.6}}) + through({{28.2, 16.6}, {24.2, 14.2}, {22.4, 11.6}}), red}},
             {}},
            // a/p_wii_luigi- 72: one line, evenly bent
            {0x1db05e12f6fe7021, {0, 0}, {{2.1, through({{5.2, 32.2}, {7.4, 33.5}, {9.9, 34}, {12.4, 33.5}, {14.6, 32.2}}), {10, 34}}}, {}},
            // a/e_borodo- 24: a mouth whose line goes past its corner; the teeth at its ends are quarters of a circle
            {0x45a52bd2a791ab2f,
             ink,
             {{0, Line{{12.4, 20.9}, {14.3, 24.5}} + through({{14.3, 24.5}, {10.2, 23.8}, {6.3, 21.2}}), white},
              {0, {{14.8, 20.2}, {21.8, 18.3}, {24.4, 24.7}, {17.4, 25.6}}, white},
              {0, {{23.8, 17.4}, {29.5, 13.6}, {32.6, 18.5}, {26.4, 23.2}}, white},
              {0, Line{{31.2, 12.5}} + through({{33.5, 9}, {35, 11}, {35.3, 13.6}, {34.5, 16.6}}), white}},
             {{0, through({{2.6, 19.2}, {6.2, 24}, {12, 27.1}, {18.5, 28.1}, {25.5, 26.9}, {31.3, 23.4}, {35.6, 18.4}, {37.3, 12.6}, {36.2, 8.4}, {34, 5.6}}) +
                      through({{33, 7.8}, {29.6, 11.4}, {24.4, 14.6}, {17.4, 17}, {9.6, 18.4}, {2.6, 18.4}}), {}},
              {1.25, through({{31.2, 5}, {33.2, 6.2}, {34.8, 8}, {35.8, 10.6}}), {}},
              {1.2, {{3.1, 19.1}, {5, 19.8}}, {}}}},
            // a/p_kuppa- 107: a finger, its line drawn as far as the hand
            {0x77176c01079db177,
             {36, 20},
             {{0, finger, {15, 30}}},
             {{0, finger, {}},
              {0, through({{2, 35.6}, {5, 28}, {10, 19.4}, {15, 12.6}, {21, 7.4}, {27, 5.1}, {32.4, 5.5}, {36.3, 9.2}, {38, 15}, {37.6, 21.8}, {35.5, 28.8}, {32, 35.6}, {28, 41.2}, {24.6, 44.9}}) + Line{{20.4, 44.9}, {17, 40}, {8, 34}, {4.8, 37}, {2.6, 36.8}}, {}}}},
            // a/e_card_smrb1- 10: a ball of fire, one circle on the other
            {0x65934ef0e91892c5,
             {12, 2},
             {{0, circle({11.7, 11.6}, 6.8, 6.8), {17, 10}}, {0, circle({10.7, 10.6}, 5.7, 5.7), {6, 11}}, {0, circle({11.8, 11.9}, 3.9, 3.9), {12, 12}}},
             {}},
            // a/e_ntl_b-, _r-, _y- 6: a block, its light and its dark side cut from corner to corner
            {0x56077c4a4e680d10, {28, 28}, block, {}},
            {0x637a1d2c1c994be, {28, 28}, block, {}},
            {0x2ed9acaa8f94954, {28, 28}, block, {}},
            // a/e_2D_manera9- 12: two coins, one behind the other, each with a border and its shade below
            {0x29fb5f445969ac47,
             {14, 4},
             {{0, circle({10.28, 13.72}, 4.65, 4.65), {7, 13}},
              {0, through({{6.23, 16}, {7.2, 17.2}, {10.28, 18.37}, {13.36, 17.2}, {14.33, 16}}) + through({{14.33, 16}, {10.28, 16.6}, {6.23, 16}}), {9, 17}},
              {0, circle({14.7, 10.1}, 7.15, 7.15), {14, 4}},
              {0, circle({14.7, 10.1}, 4.65, 4.65), {11, 9}},
              {0, through({{10.46, 12}, {11.9, 13.8}, {14.7, 14.75}, {17.5, 13.8}, {18.94, 12}}) + through({{18.94, 12}, {14.7, 12.6}, {10.46, 12}}), {13, 12}}},
             {{0, circle({14.7, 10.1}, 7.15, 7.15), {}}, {0, circle({10.28, 13.72}, 7.15, 7.15), {}}}},
            // a/e_2D_manera9- 18: the same from the other side; the light falls on the one in front from the upper left
            {0x6ddfca573f59107a,
             {4, 9},
             {{0, circle({14.7, 13.72}, 4.65, 4.65), {16, 16}},
              {0, circle({14.7, 13.02}, 3.95, 3.95), {18, 13}},
              {0, circle({10.25, 10.1}, 7.15, 7.15), {4, 9}},
              {0, circle({10.25, 10.1}, 4.65, 4.65), {13, 12}},
              {0, circle({9.95, 9.8}, 4.22, 4.22), {13, 9}},
              {0, circle({9.35, 9.2}, 3.38, 3.38), {9, 9}}},
             {{0, circle({10.25, 10.1}, 7.15, 7.15), {}}, {0, circle({14.7, 13.72}, 7.15, 7.15), {}}}},
            // a/e_2D_manera9- 4: four beads, those in the middle in front
            {0x9412f47dde6bc1b9,
             {4, 11},
             {{0, circle({8.55, 11.6}, 3.55, 3.55), {8, 11}},
              {0, circle({31.45, 11.6}, 3.55, 3.55), {31, 11}},
              {0, circle({15.5, 13.2}, 5.5, 5.5), {4, 11}},
              {0, circle({24.5, 13.2}, 5.5, 5.5), {4, 11}},
              {0, circle({15.5, 13.2}, 3.55, 3.55), {15, 13}},
              {0, circle({24.5, 13.2}, 3.55, 3.55), {24, 13}}},
             {{0, circle({8.55, 11.6}, 5.5, 5.5), {}},
              {0, circle({15.5, 13.2}, 5.5, 5.5), {}},
              {0, circle({24.5, 13.2}, 5.5, 5.5), {}},
              {0, circle({31.45, 11.6}, 5.5, 5.5), {}}}},
        };
    }();
    return all;
}

}  // namespace

std::vector<uint8_t> simple_edge(const std::vector<uint8_t>& drawn, int w, int h) { return edge_of(drawn, w, h, {}, {}, {}); }

bool draw_known(uint64_t texture, const Drawing& d, const std::vector<Color>& cleaned, std::vector<Color>& large, std::vector<uint8_t>& edge) {
    const auto k = std::ranges::find(known(), texture, &Known::texture);
    if (k == known().end()) return false;
    auto color = [&](Point p) { return cleaned[size_t(p.y) * d.w + size_t(p.x)]; };
    auto cover = [&](const Known::Shape& s) { return s.half > 0 ? cover_of(s.line, s.half, d.w, d.h) : cover_of(s.line, d.w, d.h); };
    std::ranges::fill(large, color(k->ground));
    for (const Known::Shape& s : k->shapes) {
        const std::vector<uint8_t> on = cover(s);
        const Color c = color(s.from);
        for (size_t i = 0; i < on.size(); i++)
            for (int n = 0; n < 3; n++) large[i][n] += (c[n] - large[i][n]) * float(on[i]) / 255;
    }
    for (const Known::Shape& s : k->edge) join(edge, cover(s));
    if (!k->edge.empty()) return true;
    std::vector<uint8_t> drawn;
    for (const uint32_t t : d.texels) drawn.push_back(t >> 31);
    edge = simple_edge(drawn, d.w, d.h);
    return true;
}

std::vector<Piece> fit(const FlatDrawing& d, const Trace& trace, std::vector<uint8_t>& edge) {
    constexpr float kLike = 45;  // colours of lines that belong together
    constexpr double kMost = 0.62, kUsual = 0.24;
    const int w = d.w, h = d.h, n = int(d.colors.size()), wide = w + 2 * kPad, high = h + 2 * kPad;
    auto padded = [&](auto&& value) { return redraw::padded(w, h, value); };
    struct Layered {
        int level, stage;  // stage: 0 below what lines enclose, 1 that, 2 the shapes
        Piece piece;
    };
    std::vector<Layered> out;
    struct Place {
        int level;
        Line edge;
        bool gone = false;  // drawn with the lines round it
        std::vector<size_t> pieces;
    };
    std::vector<Place> places;
    std::vector<std::pair<int, Line>> ovals;
    std::vector<Strokes> drawn_lines;
    std::vector<Line> polygons;
    bool simple = false;
    if (w * h > kLargest) return {};
    struct Level {
        Field of;                 // how much of each texel this colour and those inside it have
        std::vector<int> number;  // of the part it belongs to
        int count;
    };
    std::vector<Level> levels;
    int all = 0;
    for (int k = 0; k < n; k++) {
        Level l{padded([&](int i) {
            float s = 0;
            for (int j = k; j < n; j++) s += d.shares[size_t(j)][size_t(i)];
            return s;
        }), {}, 0};
        std::vector<uint8_t> on(l.of.v.size());
        std::ranges::transform(l.of.v, on.begin(), [](float v) { return v > 0.5f; });
        if (k) all += l.count = parts(on, wide, high, l.number);
        if (all > kMostParts) return {};
        levels.push_back(std::move(l));
    }
    for (int k = n - 1; k > 0; k--) {  // the innermost first: a border goes evenly round what lies in it
        const auto& [f, number, count] = levels[size_t(k)];
        Line above;  // the edge of what lies on top
        if (k + 1 < n) {
            const Field& top = levels[size_t(k + 1)].of;
            auto on = [&](int x, int y) { return top(x + kPad, y + kPad) > 0.3f; };
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    if (on(x, y) && !(on(x - 1, y) && on(x + 1, y) && on(x, y - 1) && on(x, y + 1))) above.push_back({x + 0.5, y + 0.5});
        }
        std::vector<uint8_t> traced(size_t(count) + 1);
        for (int part = 1; part <= count; part++) {
            // only the box round it is looked at
            int x0 = wide, y0 = high, x1 = 0, y1 = 0;
            for (int y = 0; y < high; y++)
                for (int x = 0; x < wide; x++)
                    if (number[size_t(y) * wide + x] == part) x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
            x0 = std::max(x0 - 3, 0), y0 = std::max(y0 - 3, 0), x1 = std::min(x1 + 3, wide - 1), y1 = std::min(y1 + 3, high - 1);
            auto its_own = [&](const Field& from) {
                Field out(x1 - x0 + 1, y1 - y0 + 1);
                for (int y = y0; y <= y1; y++)
                    for (int x = x0; x <= x1; x++)
                        for (int v = std::max(y - 1, 0); v <= std::min(y + 1, high - 1); v++)
                            for (int u = std::max(x - 1, 0); u <= std::min(x + 1, wide - 1); u++)
                                if (number[size_t(v) * wide + u] == part) out(x - x0, y - y0) = from(x, y);
                return out;
            };
            const Field g = its_own(f);
            const Point box_at{double(x0), double(y0)};
            std::vector<Line> lines = contours(g);
            for (Line& l : lines)
                for (Point& p : l) p = p + box_at;
            if (lines.empty()) continue;
            const Line big = moved(*std::ranges::max_element(lines, {}, area_of_box));
            auto holds = [&](const Line& l) {
                const Point m = middle(l);
                return number[size_t(std::clamp(int(m.y) + kPad, 0, high - 1)) * wide + std::clamp(int(m.x) + kPad, 0, wide - 1)] == part;
            };
            places.push_back({k, big, false, {}});
            auto add = [&](int stage, int color, std::vector<uint8_t> cover) {
                if (stage == 2) places.back().pieces.push_back(out.size());
                out.push_back({k, stage, {color, std::move(cover)}});
            };
            if (lines.size() == 1) {
                Line q;
                for (size_t i = 0; i < ovals.size() && q.empty(); i++) q = border(big, ovals[i].second);
                const Line b = q.empty() ? box(big) : Line{};
                if (q.empty()) q = b.empty() ? oval(big, above, kMost, kUsual) : b;
                if (!q.empty()) {
                    if (b.empty()) ovals.push_back({k, q});
                    add(2, k, cover_of(q, w, h));
                    simple = true;
                    continue;
                }
                // open at one end, as a finger where the hand covers it: the edge that is drawn gives the curve, the end is only filled
                Line bare;  // the empty texels beside the drawing
                auto drawn = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && d.drawn[size_t(y) * w + x]; };
                for (int y = -1; y <= h; y++)
                    for (int x = -1; x <= w; x++)
                        if (!drawn(x, y) && (drawn(x - 1, y) || drawn(x + 1, y) || drawn(x, y - 1) || drawn(x, y + 1))) bare.push_back({x + 0.5, y + 0.5});
                const Line p = even(big, 0.35);
                const std::vector<double> to_bare = gaps(p, bare), to_edge = gaps(bare, big);
                Line open, hidden;
                for (size_t i = 0; i < p.size(); i++)
                    if (to_bare[i] < 1.3) open.push_back(p[i]);
                for (size_t i = 0; i < bare.size(); i++)
                    if (to_edge[i] < 1.3) hidden.push_back(bare[i]);
                if (open.size() * 12 > p.size() && open.size() * 2 < p.size() && !(q = oval(big, hidden, 0.8, 0.32)).empty()) {
                    Line end;
                    for (int i = 0; i < w * h; i++)
                        if (number[size_t(i / w + kPad) * wide + i % w + kPad] == part) end.push_back({i % w + 0.5, i / w + 0.5});
                    const std::vector<double> far = gaps(end, open);
                    Line near;
                    for (size_t i = 0; i < end.size(); i++)
                        if (far[i] < 4.5) near.push_back(end[i]);
                    std::vector<uint8_t> cover = cover_of(q, w, h);
                    if (near.size() > 5) join(cover, cover_of(hull(near), w, h));
                    add(2, k, std::move(cover));
                    simple = true;
                    continue;
                }
            }
            // a ring, or a polygon
            std::vector<Line> loops;
            for (const Line& l : lines) {
                loops.push_back(oval(moved(l), above, kMost, kUsual));
                if (loops.back().empty() && !(loops.back() = polygon(moved(l))).empty()) polygons.push_back(loops.back());
                if (loops.back().empty()) break;
            }
            if (!loops.back().empty()) {
                std::ranges::sort(loops, std::greater{}, area_of_box);
                std::vector<uint8_t> cover = cover_of(loops[0], w, h);
                for (size_t i = 1; i < loops.size(); i++) {
                    std::vector<uint8_t> hole = cover_of(loops[i], w, h);
                    for (uint8_t& v : hole) v = uint8_t(255 - v);
                    cut(cover, hole);
                }
                for (Line& l : loops)
                    if (l.size() > 6) ovals.push_back({k, std::move(l)});
                add(2, k, std::move(cover));
                simple = true;
                continue;
            }
            std::vector<int> like;
            for (int j = k; j < n; j++)
                if (difference(d.colors[size_t(j)], d.colors[size_t(k)]) < kLike) like.push_back(j);
            std::optional<Strokes> s = strokes(g);
            bool around = false;  // the lines go round something
            if (!s && int(like.size()) < n - k) {
                s = strokes(its_own(padded([&](int i) {
                    float s = 0;
                    for (const int j : like) s += d.shares[size_t(j)][size_t(i)];
                    return s;
                })));
                around = s.has_value();
            }
            if (!s) {
                traced[size_t(part)] = 1;
                continue;
            }
            simple = true;
            for (Stroke& l : s->lines)
                for (Point& p : l.by) p = p + box_at;
            drawn_lines.push_back(*s);
            auto own = [&](const Line& l) {  // the colour that is there
                return *std::ranges::max_element(like, {}, [&](int j) {
                    double s = 0;
                    for (const Point& p : l) s += d.shares[size_t(j)][size_t(std::clamp(int(p.y), 0, h - 1)) * w + std::clamp(int(p.x), 0, w - 1)];
                    return s;
                });
            };
            for (size_t i = 0; i + 1 < places.size() && around; i++) {
                Place& inner = places[i];
                if (inner.level <= k || inner.gone || !holds(inner.edge)) continue;
                inner.gone = true;
                for (const size_t p : inner.pieces) out[p].piece.cover.clear();
                if (std::ranges::find(like, inner.level) != like.end()) continue;
                // no larger than it is; the rest up to the lines has their colour
                const Line below = wider(even(inner.edge, 0.4), s->half / 2);
                add(0, own(below), cover_of(below, w, h));
                const Line round = oval(inner.edge, {}, kMost, kUsual);
                add(1, inner.level, round.empty() ? trace(inner.level, [&](int x, int y) { return number[size_t(y + kPad) * wide + x + kPad] == part; }) : cover_of(round, w, h));
            }
            std::map<int, std::vector<uint8_t>> covers;
            std::vector<uint8_t> whole;
            for (const Stroke& l : s->lines) {
                const Line p = moved(l.points());
                const std::vector<uint8_t> c = cover_of(p, s->half, w, h);
                join(covers[own(p)], c), join(whole, c);
            }
            for (auto& [color, c] : covers) add(2, color, std::move(c));
        }
        if (std::ranges::find(traced, 1) != traced.end()) {
            std::vector<uint8_t> cover = trace(k, [&](int x, int y) {
                for (int v = y - 1; v <= y + 1; v++)
                    for (int u = x - 1; u <= x + 1; u++)
                        if (traced[size_t(number[size_t(v + kPad) * wide + u + kPad])]) return true;
                return false;
            });
            out.push_back({k, 2, {k, std::move(cover)}});
        }
    }
    if (!simple) return {};
    // what lies in an oval does not spill out of it
    for (const Place& p : places) {
        if (p.gone || p.pieces.empty()) continue;
        std::vector<uint8_t> whole;
        for (const size_t i : p.pieces) join(whole, out[i].piece.cover);
        for (const auto& [level, o] : ovals) {
            if (level >= p.level) continue;
            const std::vector<uint8_t> c = cover_of(o, w, h);
            std::vector<uint8_t> inside = whole;
            cut(inside, c);
            if (sum(inside) < 0.6 * sum(whole)) continue;
            for (const size_t i : p.pieces) cut(out[i].piece.cover, c);
            break;
        }
    }
    std::vector<Line> inner;
    for (auto& [level, o] : ovals) inner.push_back(std::move(o));
    edge = edge_of(d.drawn, w, h, inner, drawn_lines, polygons);
    std::ranges::stable_sort(out, [](const Layered& a, const Layered& b) {
        return std::tuple(a.level, a.stage, -a.piece.color) < std::tuple(b.level, b.stage, -b.piece.color);
    });
    std::vector<Piece> pieces;
    for (Layered& l : out)
        if (!l.piece.cover.empty()) pieces.push_back(std::move(l.piece));
    return pieces;
}

}  // namespace redraw
