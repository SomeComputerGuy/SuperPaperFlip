#include "forms.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

#include "pixels.h"

namespace redraw {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr float kFar = 1e18f;

using Points = std::vector<std::array<double, 2>>;

Points points(const double* p, size_t count) {
    Points out(count);
    for (size_t i = 0; i < count; i++) out[i] = {p[2 * i], p[2 * i + 1]};
    return out;
}

Points star(const std::vector<double>& p, int tips) {
    Points out;
    for (int k = 0; k < 2 * tips; k++) {
        const double r = k % 2 ? p[2] * std::clamp(p[3], 0.05, 1.2) : p[2], t = p[4] - kPi / 2 + k * kPi / tips;
        out.push_back({p[0] + r * std::cos(t), p[1] + r * std::sin(t)});
    }
    return out;
}

// the closed cubic B-spline
Points curve(const std::vector<double>& p) {
    constexpr int kParts = 8;
    const size_t n = p.size() / 2;
    Points out;
    for (size_t i = 0; i < n; i++)
        for (int k = 0; k < kParts; k++) {
            const double t = double(k) / kParts, u = 1 - t;
            const double b[4] = {u * u * u / 6, (3 * t * t * t - 6 * t * t + 4) / 6, (-3 * t * t * t + 3 * t * t + 3 * t + 1) / 6, t * t * t / 6};
            std::array<double, 2> at{};
            for (size_t j = 0; j < 4; j++)
                for (size_t c = 0; c < 2; c++) at[c] += b[j] * p[2 * ((i + n - 1 + j) % n) + c];
            out.push_back(at);
        }
    return out;
}

// the square of how far it is to the nearest of some lines
void nearest(double x0, double y0, double x1, double y1, const float* x, const float* y, size_t count, float* out) {
    const float ax = float(x0), ay = float(y0), ex = float(x1 - x0), ey = float(y1 - y0), all = 1 / (ex * ex + ey * ey + 1e-9f);
    for (size_t i = 0; i < count; i++) {
        const float dx = x[i] - ax, dy = y[i] - ay, t = std::min(std::max((dx * ex + dy * ey) * all, 0.0f), 1.0f);
        const float u = dx - ex * t, v = dy - ey * t;
        out[i] = std::min(out[i], u * u + v * v);
    }
}

// The points of a row that are no farther than `reach` from a line lie between these two.
std::pair<size_t, size_t> near_line(double ax, double ay, double bx, double by, double reach, const float* x, double y, size_t count) {
    if (ay > by) std::swap(ax, bx), std::swap(ay, by);
    if (y < ay - reach || y > by + reach) return {0, 0};
    const auto at = [&](double v) { return by - ay < 1e-9 ? ax : ax + (bx - ax) * std::clamp((v - ay) / (by - ay), 0.0, 1.0); };
    double from = at(y - reach), to = at(y + reach);
    if (by - ay < 1e-9) from = ax, to = bx;
    if (from > to) std::swap(from, to);
    const auto first = std::lower_bound(x, x + count, float(from - reach)), last = std::upper_bound(first, x + count, float(to + reach));
    return {size_t(first - x), size_t(last - x)};
}

void nearest_within(double ax, double ay, double bx, double by, double reach, const float* x, const float* y, size_t count, float* out) {
    if (!count) return;
    const auto [from, to] = near_line(ax, ay, bx, by, reach, x, double(y[0]), count);
    if (from < to) nearest(ax, ay, bx, by, x + from, y + from, to - from, out + from);
}

void polygon(const Points& p, double larger, const float* x, const float* y, size_t count, float* out, double within) {
    std::fill_n(out, count, kFar);
    thread_local std::vector<float> side;
    side.assign(count, 1.0f);
    for (size_t k = 0; k < p.size(); k++) {
        const auto &a = p[k], &b = p[(k + 1) % p.size()];
        if (within > 0) nearest_within(a[0], a[1], b[0], b[1], larger + within, x, y, count, out);
        else nearest(a[0], a[1], b[0], b[1], x, y, count, out);
        const float x0 = float(a[0]), y0 = float(a[1]), y1 = float(b[1]);
        if (y0 == y1 || (within > 0 && count && (y0 <= y[0]) == (y1 <= y[0]))) continue;
        const float steep = float(b[0] - a[0]) / (y1 - y0);
        for (size_t i = 0; i < count; i++) {
            const bool crosses = ((y0 <= y[i]) != (y1 <= y[i])) & (x[i] < x0 + (y[i] - y0) * steep);
            side[i] = crosses ? -side[i] : side[i];
        }
    }
    const float more = float(larger);
    for (size_t i = 0; i < count; i++) out[i] = side[i] * std::sqrt(out[i]) - more;
}

void lines(const std::vector<std::array<double, 4>>& all, double half, const float* x, const float* y, size_t count, float* out, double within) {
    std::fill_n(out, count, kFar);
    for (const auto& l : all)
        if (within > 0) nearest_within(l[0], l[1], l[2], l[3], std::abs(half) + within, x, y, count, out);
        else nearest(l[0], l[1], l[2], l[3], x, y, count, out);
    const float r = float(std::abs(half));
    for (size_t i = 0; i < count; i++) out[i] = std::sqrt(out[i]) - r;
}

void oval(double cx, double cy, double ra, double rb, double angle, const float* x, const float* y, size_t count, float* out) {
    const float a = float(std::max(std::abs(ra), 0.05)), b = float(std::max(std::abs(rb), 0.05));
    const float mx = float(cx), my = float(cy), c = float(std::cos(angle)), s = float(std::sin(angle));
    if (a == b) {
        for (size_t i = 0; i < count; i++) out[i] = std::sqrt((x[i] - mx) * (x[i] - mx) + (y[i] - my) * (y[i] - my)) - a;
        return;
    }
    for (size_t i = 0; i < count; i++) {
        const float dx = x[i] - mx, dy = y[i] - my, u = (dx * c + dy * s) / a, v = (dy * c - dx * s) / b;
        const float far = std::sqrt(u * u + v * v), steep = std::sqrt(u * u / (a * a) + v * v / (b * b));
        out[i] = steep < 1e-9f ? -std::min(a, b) : far * (far - 1) / steep;
    }
}

void round_box(double cx, double cy, double half_w, double half_h, double radius, double angle, const float* x, const float* y, size_t count, float* out) {
    const float w = float(std::abs(half_w)), h = float(std::abs(half_h)), r = std::min({std::max(float(radius), 0.0f), w, h});
    const float mx = float(cx), my = float(cy), c = float(std::cos(angle)), s = float(std::sin(angle));
    for (size_t i = 0; i < count; i++) {
        const float px = x[i] - mx, py = y[i] - my;
        const float dx = std::abs(px * c + py * s) - w + r, dy = std::abs(py * c - px * s) - h + r;
        const float u = std::max(dx, 0.0f), v = std::max(dy, 0.0f);
        out[i] = std::sqrt(u * u + v * v) + std::min(std::max(dx, dy), 0.0f) - r;
    }
}

struct Extent {
    double left = 1e9, top = 1e9, right = -1e9, bottom = -1e9;
    void add(double x, double y, double r = 0) { left = std::min(left, x - r), right = std::max(right, x + r), top = std::min(top, y - r), bottom = std::max(bottom, y + r); }
};

Extent extent(const Form& f) {
    const auto& p = f.p;
    Extent e;
    switch (f.kind) {
    case Kind::All: e.add(-1e6, -1e6), e.add(1e6, 1e6); break;
    case Kind::Box: case Kind::RoundBox: case Kind::OvalBox: e.add(p[0], p[1]), e.add(p[2], p[3]); break;
    case Kind::TurnedBox: e.add(p[0], p[1], std::hypot(p[2], p[3])); break;
    case Kind::Circle: e.add(p[0], p[1], std::max(std::abs(p[2]), 0.05)); break;
    case Kind::Oval: case Kind::TurnedOval: case Kind::CutOval: e.add(p[0], p[1], std::max({std::abs(p[2]), std::abs(p[3]), 0.05})); break;
    case Kind::Polygon: case Kind::Curve:
        for (size_t i = 0; i + 1 < p.size(); i += 2) e.add(p[i], p[i + 1]);
        break;
    case Kind::RoundPolygon:
        for (size_t i = 1; i + 1 < p.size(); i += 2) e.add(p[i], p[i + 1], std::max(p[0], 0.0));
        break;
    case Kind::Star4: case Kind::Star5: e.add(p[0], p[1], std::abs(p[2]) * 1.2 + std::max(p[5], 0.0)); break;
    case Kind::Line: case Kind::Angle: case Kind::Cross:
        for (size_t i = 0; i + 1 < p.size(); i += 2) e.add(p[i], p[i + 1], std::abs(p.back()));
        break;
    case Kind::Arc: e.add(p[0], p[1], std::abs(p[2]) + std::abs(p[5])); break;
    }
    return e;
}

std::string number(double v, int decimals = 3) {
    char s[64];
    std::snprintf(s, sizeof s, "%.*f", decimals, v);
    std::string out = s;
    // a library of the desktop may have set a language that writes numbers with another point (buttons.cpp)
    const size_t point = out.find_first_not_of("-0123456789");
    out.replace(point, out.size() - size_t(decimals) - point, ".");
    out.erase(out.find_last_not_of('0') + 1);
    if (out.back() == '.') out.pop_back();
    return out == "-0" ? "0" : out;
}

std::string polygon(const Points& p, double larger = 0) {
    std::string s = "P " + number(larger) + ' ' + std::to_string(p.size());
    for (const auto& [x, y] : p) s += ' ' + number(x) + ' ' + number(y);
    return s;
}

std::string lines(const std::vector<std::array<double, 4>>& all, double half) {
    std::string s = "S " + number(std::abs(half)) + ' ' + std::to_string(all.size());
    for (const auto& l : all)
        for (const double v : l) s += ' ' + number(v);
    return s;
}

std::string text(const Form& f, int w, int h) {
    const auto& p = f.p;
    const auto box = [](double l, double t, double r, double b) { return Points{{l, t}, {r, t}, {r, b}, {l, b}}; };
    const auto oval = [](double x, double y, double a, double b, double angle) {
        std::string s = "E";
        for (const double v : {x, y, std::max(std::abs(a), 0.05), std::max(std::abs(b), 0.05), angle}) s += ' ' + number(v);
        return s;
    };
    switch (f.kind) {
    case Kind::All: return polygon(box(-9, -9, w + 9, h + 9));
    case Kind::Box: return polygon(box(p[0], p[1], p[2], p[3]));
    case Kind::RoundBox: case Kind::TurnedBox: {
        const bool turned = f.kind == Kind::TurnedBox;
        const double cx = turned ? p[0] : (p[0] + p[2]) / 2, cy = turned ? p[1] : (p[1] + p[3]) / 2, a = turned ? p[5] : 0;
        const double hw = std::abs(turned ? p[2] : (p[2] - p[0]) / 2), hh = std::abs(turned ? p[3] : (p[3] - p[1]) / 2);
        const double r = std::min({std::max(p[4], 0.0), hw, hh}), c = std::cos(a), s = std::sin(a);
        Points v = box(r - hw, r - hh, hw - r, hh - r);
        for (auto& [x, y] : v) {
            const double u = x;
            x = cx + u * c - y * s, y = cy + u * s + y * c;
        }
        return polygon(v, r);
    }
    case Kind::OvalBox: {
        const auto [l, r] = std::minmax(p[0], p[2]);
        const auto [t, b] = std::minmax(p[1], p[3]);
        const double rx = std::clamp(p[4], 0.05, std::max((r - l) / 2, 0.05)), ry = std::clamp(p[5], 0.05, std::max((b - t) / 2, 0.05));
        const std::array<double, 3> corners[] = {{r - rx, t + ry, -kPi / 2}, {r - rx, b - ry, 0}, {l + rx, b - ry, kPi / 2}, {l + rx, t + ry, kPi}};
        Points v;
        for (const auto& [x, y, from] : corners)
            for (int i = 0; i <= 24; i++) v.push_back({x + rx * std::cos(from + i * kPi / 48), y + ry * std::sin(from + i * kPi / 48)});
        return polygon(v);
    }
    case Kind::Circle: return oval(p[0], p[1], p[2], p[2], 0);
    case Kind::Oval: return oval(p[0], p[1], p[2], p[3], 0);
    case Kind::TurnedOval: return oval(p[0], p[1], p[2], p[3], p[4]);
    case Kind::CutOval: {
        constexpr int kSides = 240;
        const double nx = std::cos(p[4]), ny = std::sin(p[4]);
        const auto at = [&](int i) { return std::array{p[0] + std::abs(p[2]) * std::cos(i * 2 * kPi / kSides), p[1] + std::abs(p[3]) * std::sin(i * 2 * kPi / kSides)}; };
        const auto over = [&](const std::array<double, 2>& v) { return (v[0] - p[0]) * nx + (v[1] - p[1]) * ny - p[5]; };
        Points v;
        for (int i = 0; i < kSides; i++) {
            const auto a = at(i), b = at(i + 1);
            const double u = over(a), n = over(b);
            if (u <= 0) v.push_back(a);
            if ((u <= 0) != (n <= 0)) v.push_back({a[0] + (b[0] - a[0]) * u / (u - n), a[1] + (b[1] - a[1]) * u / (u - n)});
        }
        return polygon(v);
    }
    case Kind::Polygon: return polygon(points(p.data(), p.size() / 2));
    case Kind::RoundPolygon: return polygon(points(p.data() + 1, p.size() / 2), std::max(p[0], 0.0));
    case Kind::Star4: return polygon(star(p, 4), std::max(p[5], 0.0));
    case Kind::Star5: return polygon(star(p, 5), std::max(p[5], 0.0));
    case Kind::Line: return lines({{p[0], p[1], p[2], p[3]}}, p[4]);
    case Kind::Angle: return lines({{p[0], p[1], p[2], p[3]}, {p[2], p[3], p[4], p[5]}}, p[6]);
    case Kind::Cross: return lines({{p[0], p[1], p[2], p[3]}, {p[4], p[5], p[6], p[7]}}, p[8]);
    case Kind::Arc: {
        const double half = std::clamp(p[4], 0.0, kPi);
        const int n = std::max(2, int(std::ceil(half * 2 * std::sqrt(std::max(p[2], 1.0) / 8 / 0.004))));
        std::vector<std::array<double, 4>> all;
        for (int i = 0; i < n; i++) {
            const double a = p[3] - half + 2 * half * i / n, b = p[3] - half + 2 * half * (i + 1) / n;
            all.push_back({p[0] + p[2] * std::cos(a), p[1] + p[2] * std::sin(a), p[0] + p[2] * std::cos(b), p[1] + p[2] * std::sin(b)});
        }
        return lines(all, p[5]);
    }
    case Kind::Curve: return polygon(curve(p));
    }
    return {};
}

std::string text(const Rgba& c) {
    char s[16];
    int v[4];
    for (size_t i = 0; i < 4; i++) v[i] = std::clamp(int(std::lround(c[i])), 0, 255);
    std::snprintf(s, sizeof s, "%02x%02x%02x%02x", v[0], v[1], v[2], v[3]);
    return s;
}

}  // namespace

void outside(const Form& f, const float* x, const float* y, size_t count, float* out, double within) {
    const auto& p = f.p;
    switch (f.kind) {
    case Kind::All: std::fill_n(out, count, -1000.0f); return;
    case Kind::Box: round_box((p[0] + p[2]) / 2, (p[1] + p[3]) / 2, (p[2] - p[0]) / 2, (p[3] - p[1]) / 2, 0, 0, x, y, count, out); return;
    case Kind::RoundBox: round_box((p[0] + p[2]) / 2, (p[1] + p[3]) / 2, (p[2] - p[0]) / 2, (p[3] - p[1]) / 2, p[4], 0, x, y, count, out); return;
    case Kind::TurnedBox: round_box(p[0], p[1], p[2], p[3], p[4], p[5], x, y, count, out); return;
    case Kind::OvalBox: {
        const float cx = float(p[0] + p[2]) / 2, cy = float(p[1] + p[3]) / 2, w = float(std::abs(p[2] - p[0])) / 2, h = float(std::abs(p[3] - p[1])) / 2;
        const float a = std::max(0.05f, std::min(float(p[4]), w)), b = std::max(0.05f, std::min(float(p[5]), h));
        for (size_t i = 0; i < count; i++) {
            const float dx = std::abs(x[i] - cx), dy = std::abs(y[i] - cy), u = dx - w + a, v = dy - h + b;
            if (u > 0 && v > 0) {
                const float far = std::hypot(u / a, v / b), steep = std::hypot(u / (a * a), v / (b * b));
                out[i] = far * (far - 1) / std::max(steep, 1e-9f);
            } else out[i] = std::max(dx - w, dy - h);
        }
        return;
    }
    case Kind::Circle: oval(p[0], p[1], p[2], p[2], 0, x, y, count, out); return;
    case Kind::Oval: oval(p[0], p[1], p[2], p[3], 0, x, y, count, out); return;
    case Kind::TurnedOval: oval(p[0], p[1], p[2], p[3], p[4], x, y, count, out); return;
    case Kind::CutOval: {
        oval(p[0], p[1], p[2], p[3], 0, x, y, count, out);
        const float cx = float(p[0]), cy = float(p[1]), nx = float(std::cos(p[4])), ny = float(std::sin(p[4])), d = float(p[5]);
        for (size_t i = 0; i < count; i++) out[i] = std::max(out[i], (x[i] - cx) * nx + (y[i] - cy) * ny - d);
        return;
    }
    case Kind::Polygon: polygon(points(p.data(), p.size() / 2), 0, x, y, count, out, within); return;
    case Kind::RoundPolygon: polygon(points(p.data() + 1, p.size() / 2), std::max(p[0], 0.0), x, y, count, out, within); return;
    case Kind::Star4: polygon(star(p, 4), std::max(p[5], 0.0), x, y, count, out, within); return;
    case Kind::Star5: polygon(star(p, 5), std::max(p[5], 0.0), x, y, count, out, within); return;
    case Kind::Line: lines({{p[0], p[1], p[2], p[3]}}, p[4], x, y, count, out, within); return;
    case Kind::Angle: lines({{p[0], p[1], p[2], p[3]}, {p[2], p[3], p[4], p[5]}}, p[6], x, y, count, out, within); return;
    case Kind::Cross: lines({{p[0], p[1], p[2], p[3]}, {p[4], p[5], p[6], p[7]}}, p[8], x, y, count, out, within); return;
    case Kind::Arc: {
        const float cx = float(p[0]), cy = float(p[1]), r = float(p[2]), c = float(std::cos(p[3])), s = float(std::sin(p[3])), half = float(std::abs(p[5]));
        const float most = float(std::clamp(p[4], 0.0, kPi)), ec = std::cos(most), es = std::sin(most);
        for (size_t i = 0; i < count; i++) {
            const float dx = x[i] - cx, dy = y[i] - cy, u = dx * c + dy * s, v = std::abs(dy * c - dx * s), far = std::sqrt(u * u + v * v);
            const float end = std::sqrt((u - r * ec) * (u - r * ec) + (v - r * es) * (v - r * es));
            out[i] = (u >= far * ec ? std::abs(far - r) : end) - half;
        }
        return;
    }
    case Kind::Curve: polygon(curve(p), 0, x, y, count, out, within); return;
    }
}

std::vector<double> steps(const Form& f) {
    std::vector<double> s(f.p.size(), 0.2);
    const auto angle = [&](size_t i, double r) { s[i] = 0.2 / std::max(r, 2.0); };
    if (f.kind == Kind::TurnedBox) angle(5, std::max(f.p[2], f.p[3]));
    if (f.kind == Kind::TurnedOval || f.kind == Kind::CutOval) angle(4, std::max(f.p[2], f.p[3]));
    if (f.kind == Kind::Star4 || f.kind == Kind::Star5) angle(3, f.p[2]), angle(4, f.p[2]);
    if (f.kind == Kind::Arc) angle(3, f.p[2]), angle(4, f.p[2]);
    return s;
}

Cover cover(const Form& f, int w, int h) {
    const Extent e = extent(f);
    const auto place = [](double v, int most) { return int(std::clamp(v * kTimes, 0.0, double(most * kTimes))); };
    Cover c{std::max(place(e.left, w) - 1, 0), std::max(place(e.top, h) - 1, 0), std::min(place(e.right, w) + 2, w * kTimes), std::min(place(e.bottom, h) + 2, h * kTimes), {}};
    const size_t across = size_t(std::max(c.right - c.left, 0)), down = size_t(std::max(c.bottom - c.top, 0));
    c.part.resize(across * down);
    std::vector<float> x(across), y(across);
    for (size_t i = 0; i < across; i++) x[i] = (float(c.left) + float(i) + 0.5f) / kTimes;
    for (size_t j = 0; j < down; j++) {
        std::ranges::fill(y, (float(c.top) + float(j) + 0.5f) / kTimes);
        float* const out = &c.part[j * across];
        outside(f, x.data(), y.data(), across, out, 0.75 / kTimes);
        for (size_t i = 0; i < across; i++) out[i] = std::min(std::max(0.5f - out[i] * kTimes, 0.0f), 1.0f);
    }
    return c;
}

void lay(Sheet& to, const Cover& c, const Layer& l) {
    const Filling& f = l.filling;
    const auto across = size_t(std::max(c.right - c.left, 0));
    std::array<float, 4> flat{};
    if (f.kind == 'f')
        for (size_t k = 0; k < 4; k++) flat[k] = float(f.colors[0][k] / 255);
    const double nx = std::cos(f.from[0]), ny = std::sin(f.from[0]);
    for (int y = c.top; y < c.bottom; y++)
        for (int x = c.left; x < c.right; x++) {
            const float part = c.part[size_t(y - c.top) * across + size_t(x - c.left)];
            if (part <= 0) continue;
            std::array<float, 4>& t = to.all[size_t(y) * to.w * kTimes + x];
            std::array<float, 4> color = flat;
            if (f.kind == 'l' || f.kind == 'r') {
                const double u = (x + 0.5) / kTimes, v = (y + 0.5) / kTimes;
                const double at = f.kind == 'l' ? u * nx + v * ny : std::hypot((u - f.from[0]) / f.from[2], (v - f.from[1]) / f.from[3]);
                size_t n = 1;
                while (n + 1 < f.at.size() && f.at[n] < at) n++;
                const double s = std::clamp((at - f.at[n - 1]) / std::max(f.at[n] - f.at[n - 1], 1e-6), 0.0, 1.0);
                for (size_t k = 0; k < 4; k++) color[k] = float((f.colors[n - 1][k] + (f.colors[n][k] - f.colors[n - 1][k]) * s) / 255);
            }
            const float over = part * color[3], left = 1 - (l.instead || f.kind == '-' ? part : over);
            for (size_t k = 0; k < 3; k++) t[k] = t[k] * left + color[k] * over;
            t[3] = t[3] * left + over;
        }
}

Sheet lay(const std::vector<Layer>& layers, const std::vector<Cover>& covers, int w, int h) {
    Sheet s{w, h, std::vector<std::array<float, 4>>(size_t(w) * h * kTimes * kTimes)};
    for (size_t i = 0; i < layers.size(); i++) lay(s, covers[i], layers[i]);
    return s;
}

std::vector<std::array<float, 4>> shrunk(const Sheet& s) {
    std::vector<std::array<float, 4>> out(size_t(s.w) * s.h);
    for (int y = 0; y < s.h * kTimes; y++)
        for (int x = 0; x < s.w * kTimes; x++)
            for (size_t k = 0; k < 4; k++) out[size_t(y / kTimes) * s.w + x / kTimes][k] += s.all[size_t(y) * s.w * kTimes + x][k] / (kTimes * kTimes);
    return out;
}

std::string text(const std::vector<Layer>& layers, int w, int h) {
    std::string s;
    for (const Layer& l : layers) {
        if (!s.empty()) s += ' ';
        s += text(l.form, w, h) + ' ';
        const Filling& f = l.filling;
        if (f.kind == '-') {
            s += '-';
            continue;
        }
        if (l.instead) s += '=';
        s += f.kind;
        if (f.kind == 'f') {
            s += ' ' + text(f.colors[0]);
            continue;
        }
        for (size_t i = 0; i < (f.kind == 'l' ? 1 : 4); i++) s += ' ' + number(f.from[i], f.kind == 'l' ? 6 : 3);
        s += ' ' + std::to_string(f.at.size());
        for (size_t i = 0; i < f.at.size(); i++) s += ' ' + number(f.at[i]) + ' ' + text(f.colors[i]);
    }
    return s;
}

}  // namespace redraw
