#include "models.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <numeric>
#include <optional>
#include <string_view>

namespace redraw {
namespace {

constexpr double kPi = std::numbers::pi;
using Numbers = std::vector<double>;

struct Piece {
    Kind kind;
    Numbers p;
    int color;  // which one; kHole: none
};
constexpr int kHole = -1;
using Pieces = std::vector<Piece>;
using Build = std::function<Pieces(const Numbers&)>;

struct Plan {
    std::vector<Numbers> starts;
    Numbers step;
    Build build;
    int first_row = 0;  // what is above doesn't count
};

constexpr double kFar = 99;  // beyond any edge of these pictures, for parts that go on there

Piece box(double left, double top, double right, double bottom, int color) { return {Kind::Box, {left, top, right, bottom}, color}; }
Piece circle(double x, double y, double r, int color) { return {Kind::Circle, {x, y, r}, color}; }
Numbers part(const Numbers& v, size_t from, size_t count) { return {v.begin() + std::ptrdiff_t(from), v.begin() + std::ptrdiff_t(from + count)}; }
Numbers same(double v, size_t count) { return Numbers(count, v); }

// ---- fitting

// Finds the numbers of a plan. The colours are none of them: for given shapes they follow from the texels.
class Tuner {
public:
    Tuner(const Drawing& d, Build build, int first_row = 0) : w_(d.w), h_(d.h), build_(std::move(build)), first_row_(first_row) {
        for (const uint32_t t : d.texels) {
            const float a = float(t >> 24) / 255;
            texels_.push_back({float(t & 255) / 255 * a, float(t >> 8 & 255) / 255 * a, float(t >> 16 & 255) / 255 * a, a});
        }
    }

    struct Result {
        Numbers v;
        double cost;
    };

    Result run(Numbers v, const Numbers& step, int rounds, double soft) {
        const size_t n = v.size();
        const auto cost = [&](const std::vector<float>& r) {
            double sum = 0;
            for (const float e : r) sum += std::sqrt(1 + double(e) * e / (soft * soft)) - 1;
            return sum;
        };
        std::vector<float> r = off(v);
        double now = cost(r), hold = 0.01;
        for (int round = 0; round < rounds; round++) {
            keep_ = true;  // the covers of v; all others differ in few pieces
            off(v);
            keep_ = false;
            std::vector<std::vector<float>> slope(n);
            for (size_t i = 0; i < n; i++) {
                Numbers a = v, b = v;
                a[i] += step[i], b[i] -= step[i];
                slope[i] = off(a);
                const std::vector<float> down = off(b);
                for (size_t k = 0; k < r.size(); k++) slope[i][k] = (slope[i][k] - down[k]) / 2;
            }
            std::vector<float> weight(r.size());
            for (size_t k = 0; k < r.size(); k++) weight[k] = float(1 / std::sqrt(1 + double(r[k]) * r[k] / (soft * soft)));
            Numbers a(n * n), b(n);
            for (size_t i = 0; i < n; i++) {
                std::vector<float> row(r.size());
                for (size_t k = 0; k < r.size(); k++) row[k] = slope[i][k] * weight[k], b[i] -= double(row[k]) * r[k];
                for (size_t j = 0; j <= i; j++) {
                    double sum = 0;
                    for (size_t k = 0; k < r.size(); k++) sum += double(row[k] * slope[j][k]);
                    a[i * n + j] = a[j * n + i] = sum;
                }
            }
            bool more = false;
            for (int tries = 0; tries < 7; tries++, hold *= 4) {
                Numbers m = a, d = b, q = v;
                for (size_t i = 0; i < n; i++) m[i * n + i] += hold * (a[i * n + i] + 1e-4);
                if (!solved(std::move(m), d, n)) continue;
                for (size_t i = 0; i < n; i++) q[i] += std::clamp(d[i], -6.0, 6.0) * step[i];
                std::vector<float> next = off(q);
                const double e = cost(next);
                if (!(e < now)) continue;
                more = now - e > 1e-3 * now;
                v = std::move(q), r = std::move(next), now = e, hold = std::max(hold / 4, 1e-4);
                break;
            }
            if (!more) break;
        }
        kept_.clear();
        return {std::move(v), now};
    }

    // How far the finished layers are from the picture.
    double apart(const std::vector<Layer>& layers) const {
        std::vector<Cover> covers;
        for (const Layer& l : layers) covers.push_back(cover(l.form, w_, h_));
        const auto small = shrunk(lay(layers, covers, w_, h_));
        double sum = 0;
        for (size_t i = 0; i < small.size(); i++)
            for (size_t k = 0; k < 4; k++) sum += std::abs(small[i][k] - texels_[i][k]);
        return sum;
    }

    // `shaded`: a colour may be a run. `light`: the only colour falls off from that place.
    std::vector<Layer> layers(const Numbers& v, bool shaded = false, const Point* light = nullptr) {
        const Pieces pieces = build_(v);
        const std::vector<std::vector<float>> parts = parts_of(pieces);
        const std::vector<Rgba> mixed = colors(parts);
        std::vector<Filling> fillings;
        for (size_t c = 0; c < parts.size(); c++) {
            // from the texels that are of nothing else, if there are some
            std::vector<Rgba> own;
            std::vector<Point> at;
            for (size_t i = 0; i < texels_.size(); i++)
                if (parts[c][i] > 0.99f && texels_[i][3] > 0.99f && int(i) / w_ >= (shaded ? first_row_ : 0)) {
                    own.push_back({texels_[i][0] * 255.0, texels_[i][1] * 255.0, texels_[i][2] * 255.0, 255});
                    at.push_back({double(int(i) % w_) + 0.5, double(int(i) / w_) + 0.5});
                }
            Rgba color{mixed[c][0] * 255, mixed[c][1] * 255, mixed[c][2] * 255, 255};
            if (own.size() >= 6)
                for (size_t k = 0; k < 3; k++) {
                    std::vector<double> all;
                    for (const Rgba& t : own) all.push_back(t[k]);
                    std::ranges::sort(all);
                    color[k] = (all[all.size() / 2] + all[(all.size() - 1) / 2]) / 2;
                }
            Filling f{'f', {}, {}, {color}};
            if (light) f = falling_off(own, at, *light);
            else if (shaded && own.size() >= 10) f = fill(own, at, false).filling;
            fillings.push_back(std::move(f));
        }
        std::vector<Layer> out;
        for (const Piece& p : pieces) out.push_back({{p.kind, p.p}, p.color == kHole ? Filling{'-', {}, {}, {}} : fillings[size_t(p.color)], false});
        return out;
    }

private:
    // How much of each texel each colour has.
    std::vector<std::vector<float>> parts_of(const Pieces& pieces) {
        int n = 0;
        for (const Piece& p : pieces) n = std::max(n, p.color + 1);
        const size_t across = size_t(w_) * kTimes, all = across * size_t(h_) * kTimes;
        std::vector<std::vector<float>> sheet(static_cast<size_t>(n), std::vector<float>(all));
        if (keep_) kept_.clear();
        for (size_t i = 0; i < pieces.size(); i++) {
            const Piece& p = pieces[i];
            const bool known = !keep_ && i < kept_.size() && kept_[i].first == p.p;
            Cover made;
            if (!known) made = cover({p.kind, p.p}, w_, h_);
            const Cover& c = known ? kept_[i].second : made;
            const size_t width = size_t(std::max(c.right - c.left, 0));
            for (int y = c.top; y < c.bottom; y++) {
                const float* const from = &c.part[size_t(y - c.top) * width];
                for (size_t k = 0; k < sheet.size(); k++) {
                    float* const to = &sheet[k][size_t(y) * across + size_t(c.left)];
                    if (int(k) == p.color)
                        for (size_t x = 0; x < width; x++) to[x] = to[x] * (1 - from[x]) + from[x];
                    else
                        for (size_t x = 0; x < width; x++) to[x] *= 1 - from[x];
                }
            }
            if (keep_) kept_.push_back({p.p, std::move(made)});
        }
        std::vector<std::vector<float>> out(sheet.size(), std::vector<float>(texels_.size()));
        for (size_t k = 0; k < sheet.size(); k++)
            for (int y = 0; y < h_ * kTimes; y++)
                for (int x = 0; x < w_; x++) {
                    const float* const from = &sheet[k][size_t(y) * across + size_t(x) * kTimes];
                    out[k][size_t(y / kTimes) * w_ + x] += (from[0] + from[1] + from[2] + from[3]) / (kTimes * kTimes);
                }
        return out;
    }

    std::vector<Rgba> colors(const std::vector<std::vector<float>>& parts) const {
        const size_t n = parts.size(), first = size_t(first_row_) * w_;
        std::vector<Rgba> out(n);
        std::vector<double> weight(texels_.size(), 1.0);
        for (int round = 0; round < 3; round++) {  // texels that are of none of the colours count less
            Numbers a(n * n), b(n * 3);
            for (size_t i = 0; i < n; i++) {
                for (size_t t = first; t < texels_.size(); t++) {
                    const double much = parts[i][t] * weight[t];
                    if (much == 0) continue;
                    for (size_t j = 0; j <= i; j++) a[i * n + j] += much * parts[j][t];
                    for (size_t k = 0; k < 3; k++) b[i * 3 + k] += much * texels_[t][k];
                }
                a[i * n + i] += 1e-6;
                for (size_t k = 0; k < 3; k++) b[i * 3 + k] += 5e-7;
                for (size_t j = 0; j < i; j++) a[j * n + i] = a[i * n + j];
            }
            if (!solved(std::move(a), b, n, 3)) break;
            for (size_t t = first; t < texels_.size(); t++) {
                double most = 0;
                for (size_t k = 0; k < 3; k++) {
                    double c = -double(texels_[t][k]);
                    for (size_t i = 0; i < n; i++) c += parts[i][t] * b[i * 3 + k];
                    most = std::max(most, std::abs(c));
                }
                weight[t] = 1 / std::sqrt(1 + most * most / 0.01);
            }
            for (size_t i = 0; i < n; i++)
                for (size_t k = 0; k < 3; k++) out[i][k] = std::clamp(b[i * 3 + k], 0.0, 1.0);
        }
        return out;
    }

    std::vector<float> off(const Numbers& v) {
        const std::vector<std::vector<float>> parts = parts_of(build_(v));
        const std::vector<Rgba> c = colors(parts);
        std::vector<float> out;
        out.reserve(texels_.size() * 4);
        for (size_t t = size_t(first_row_) * w_; t < texels_.size(); t++) {
            std::array<float, 4> sum{};
            for (size_t i = 0; i < parts.size(); i++) {
                for (size_t k = 0; k < 3; k++) sum[k] += parts[i][t] * float(c[i][k]);
                sum[3] += parts[i][t];
            }
            for (size_t k = 0; k < 4; k++) out.push_back(sum[k] - texels_[t][k]);
        }
        return out;
    }

    static Filling falling_off(const std::vector<Rgba>& own, const std::vector<Point>& at, const Point& light) {
        const std::vector<double> places{0, 1.8, 3.3, 4.9};
        const size_t n = places.size();
        Numbers a(n * n), b(n * 3);
        for (size_t i = 0; i < n; i++) a[i * n + i] = 1e-9;
        for (size_t t = 0; t < own.size(); t++) {
            const double far = std::min(std::hypot(at[t][0] - light[0], at[t][1] - light[1]), places.back());
            size_t i = 0;
            while (i + 2 < n && places[i + 1] < far) i++;
            const double s = (far - places[i]) / (places[i + 1] - places[i]), w[2] = {1 - s, s};
            for (size_t u = 0; u < 2; u++) {
                for (size_t v = 0; v < 2; v++) a[(i + u) * n + i + v] += w[u] * w[v];
                for (size_t k = 0; k < 3; k++) b[(i + u) * 3 + k] += w[u] * own[t][k];
            }
        }
        Filling f{'r', {light[0], light[1], 1, 1}, places, {}};
        if (!solved(std::move(a), b, n, 3)) b.assign(n * 3, 255);
        for (size_t i = 0; i < n; i++) {
            Rgba c{0, 0, 0, 255};
            for (size_t k = 0; k < 3; k++) {  // a texel is the mean of its place, so the middle is a little brighter than that
                const double v = std::clamp(b[i * 3 + k], 0.0, 255.0);
                c[k] = v + (255 - v) * 0.24 * (1 - places[i] / places.back());
            }
            f.colors.push_back(c);
        }
        return f;
    }

    int w_, h_;
    Build build_;
    int first_row_;
    std::vector<std::array<float, 4>> texels_;
    bool keep_ = false;
    std::vector<std::pair<Numbers, Cover>> kept_;
};

// ---- the models: numbers to begin with, from the size of what is drawn, and the pieces for given numbers

struct Bounds {
    double l, t, r, b;
    double w() const { return r - l; }
    double h() const { return b - t; }
    double x(double part) const { return l + w() * part; }
    double y(double part) const { return t + h() * part; }
};

std::optional<Bounds> bounds(const Drawing& d) {
    int l = d.w, t = d.h, r = 0, b = 0;
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++)
            if (d.texels[size_t(y) * d.w + x] >> 24 > 128) l = std::min(l, x), r = std::max(r, x + 1), t = std::min(t, y), b = std::max(b, y + 1);
    if (r <= l) return {};
    return Bounds{double(l), double(t), double(r), double(b)};
}

Plan tile(Bounds b, const Drawing& d) {
    if (std::ranges::none_of(d.texels, [](uint32_t t) { return t >> 24 < 128; })) b = {1, 1, d.w - 2.0, d.h - 2.0};
    Plan p{{}, same(0.15, 10), [](const Numbers& v) {
        return Pieces{box(v[0], v[1], v[2], v[3], 0), {Kind::Polygon, {v[0], v[1], v[2], v[1], v[0], v[3]}, 1}, box(v[4], v[5], v[8], v[9], 2), box(v[4], v[5], v[6], v[7], 3)};
    }};
    for (const double q : {0.12, 0.16})
        for (const double e : {0.6, 1.4}) {
            const double in = b.w() * q;
            p.starts.push_back({b.l, b.t, b.r, b.b, b.l + in, b.t + in, b.r - in - e, b.b - in - e, b.r - in, b.b - in});
        }
    return p;
}

Plan rings(const Bounds& b, int n) {
    const double x = (b.l + b.r) / 2, y = (b.t + b.b) / 2, radius = (b.w() + b.h()) / 4;
    Plan p{{}, same(0.15, size_t(3 * n)), [n](const Numbers& v) {
        Pieces out;
        for (int i = 0; i < n; i++) out.push_back(circle(v[size_t(3 * i)], v[size_t(3 * i + 1)], v[size_t(3 * i + 2)], n == 2 && i ? kHole : i));
        return out;
    }};
    for (const double q : {0.5, 0.6, 0.8, 1.0}) {
        Numbers v;
        for (int i = 0; i < n; i++) v.insert(v.end(), {x, y, radius * (1 - q * i / n)});
        p.starts.push_back(v);
    }
    return p;
}

Plan star(const Bounds& b, bool hole) {
    const double x = (b.l + b.r) / 2, radius = b.h() * 0.53, y = b.t + radius;
    Plan p{{}, {0.15, 0.15, 0.15, 0.02, 0.15, 0.15, 0.02}, [hole](const Numbers& v) {
        constexpr double kRound = 0.3;
        return Pieces{{Kind::Star5, {v[0], v[1], v[2], v[3], 0, kRound}, 0}, {Kind::Star5, {v[0], v[4], v[5], v[6], 0, kRound}, hole ? kHole : 1}};
    }};
    for (const double q : {0.45, 0.55})
        for (const double k : {0.5, 0.65, 0.8}) p.starts.push_back({x, y, radius, q, y, radius * k, q});
    return p;
}

Plan crosshair(const Bounds& b) {
    const double x = (b.l + b.r) / 2, y = (b.t + b.b) / 2, r = b.w() / 2;
    const Build build = [](const Numbers& v) {
        Pieces out;
        // four bars around x, y from `from` to `to`; half their width upright and level
        const auto bars = [&](double x, double y, double from, double to, double h, double k, int color) {
            out.insert(out.end(), {box(x - h, y - to, x + h, y - from, color), box(x - h, y + from, x + h, y + to, color), box(x - to, y - k, x - from, y + k, color), box(x + from, y - k, x + to, y + k, color)});
        };
        // the ring: middle, four edges; the light bars: middle, end, half widths, start; the red ones: the same with one width
        out.push_back(circle(v[0], v[1], v[2], 0));
        bars(v[6], v[7], v[11], v[8], v[9], v[10], 0);
        out.insert(out.end(), {circle(v[0], v[1], v[3], 1), circle(v[0], v[1], v[4], 0), circle(v[0], v[1], v[5], kHole)});
        bars(v[6], v[7], v[11], v[4] - 0.4, v[10], v[10], 0);
        bars(v[12], v[13], v[16], v[14], v[15], v[15], 1);
        return out;
    };
    return {{{x, y, r * 0.72, r * 0.66, r * 0.46, r * 0.4, x, y, r, 3.3, 3.3, r * 0.16, x, y, r - 1.3, 2, r * 0.22}}, same(0.15, 17), build};
}

Plan triangles(const Bounds& b) {
    Plan p{{}, same(0.15, 10), [](const Numbers& v) {
        return Pieces{{Kind::Polygon, {v[0], v[1], v[2], v[4], v[3], v[4]}, 0}, {Kind::Polygon, {v[5], v[6], v[7], v[9], v[8], v[9]}, 1}};
    }};
    for (const double k : {0.5, 0.7, 0.9}) p.starts.push_back({b.x(k), b.t - 1, b.l - 0.5, b.r + 0.5, b.b, b.x(k), b.y(0.25), b.x(0.2), b.x(0.85), b.y(0.88)});
    return p;
}

// Dark inside with a light rim; a paper with a cut corner, on it three equal lines and a picture; a corner folded over.
Plan card(const Bounds& b) {
    Plan p{{}, same(0.15, 29), [](const Numbers& v) {
        const double l = v[10], t = v[11], r = v[12], e = v[13], cut = v[14];
        Pieces out{{Kind::RoundBox, part(v, 0, 5), 0}, {Kind::RoundBox, part(v, 5, 5), 1}, {Kind::Polygon, {l, t, r, t, r, e, l + cut, e, l, e - cut}, 2}};
        for (int k = 0; k < 3; k++) out.push_back(box(v[15] + k * v[17], v[18], v[15] + k * v[17] + v[16], v[18] + v[16], 3));
        out.push_back(box(v[19], v[20], v[21], v[22], 4));
        out.push_back({Kind::Polygon, part(v, 23, 6), 5});
        return out;
    }};
    p.step[16] = 0;  // how large the writing is: small and dark looks the same as large and pale, so it is taken as given
    for (const double k : {0.0, 1.5})
        p.starts.push_back({b.l, b.t, b.r, b.b, 2.4, b.l + 0.9, b.t + 0.7, b.r - 1.2, b.b - 0.9, 1.3, b.x(0.1), b.y(0.1), b.x(0.9), b.y(0.8), b.w() * 0.15, b.x(0.45) + k, b.w() * 0.085, b.w() * 0.12, b.y(0.15),
            b.x(0.15), b.y(0.25), b.x(0.85), b.y(0.65), b.x(0.35), b.y(0.85), b.x(0.6), b.y(0.85), b.x(0.5), b.b});
    return p;
}

// a quarter of a ring that runs into two straight ends
Plan quarter_frame(const Bounds& b) {
    Plan p{{}, same(0.15, 14), [](const Numbers& v) {
        return Pieces{circle(v[0], v[1], v[2], 0), circle(v[3], v[4], v[5], kHole), box(v[6], v[7], kFar, v[8], 0), box(v[10], v[9], v[11], kFar, 0), box(v[12], -kFar, kFar, kFar, kHole), box(-kFar, v[13], kFar, kFar, kHole)};
    }};
    for (const double q : {0.8, 0.87}) p.starts.push_back({b.r, b.b, b.w(), b.r, b.b, b.w() * q, b.r - 3, b.t, b.y(0.45), b.b - 3, b.l, b.x(0.45), b.r, b.b});
    return p;
}

// two rounded boxes, two smaller ones on them, a box and four lines
Plan plus(const Bounds& b) {
    Plan p{{}, same(0.15, 33), [](const Numbers& v) {
        const auto rounded = [&](size_t from, double radius, int color) {
            Numbers n = part(v, from, 4);
            n.push_back(radius);
            return Piece{Kind::RoundBox, n, color};
        };
        const double x = v[18], y = v[19], half = v[20];
        return Pieces{rounded(0, v[16], 0), rounded(4, v[16], 0), rounded(8, v[17], 1), rounded(12, v[17], 1), box(v[21], v[22], v[23], v[24], 2),
            {Kind::Line, {x, v[25], x, v[26], half}, 3}, {Kind::Line, {x, v[27], x, v[28], half}, 3}, {Kind::Line, {v[29], y, v[30], y, half}, 3}, {Kind::Line, {v[31], y, v[32], y, half}, 3}};
    }};
    for (const double q : {0.32, 0.36})
        for (const double d : {1.5, 2.0})
            p.starts.push_back({b.l, b.y(q), b.r, b.y(1 - q), b.x(q), b.t, b.x(1 - q), b.b, b.l + d, b.y(q) + d, b.r - d, b.y(1 - q) - d, b.x(q) + d, b.t + d, b.x(1 - q) - d, b.b - d, 2.5, 1, (b.l + b.r) / 2, (b.t + b.b) / 2, 0.6,
                b.x(q) + d, b.y(1 - q) - d, b.x(1 - q) - d, b.b - d, b.t + 3, b.y(0.27), b.y(0.65), b.b - 4, b.l + 3, b.x(0.27), b.x(0.73), b.r - 3});
    return p;
}

// a cut stone with four sides on a stem with two teeth, all with a light rim
Plan key(const Bounds& b) {
    Plan p{{}, same(0.15, 17), [](const Numbers& v) {
        const double x = v[0], y = v[1], r = v[2], g = v[3], gap = v[4], s = v[5], out = v[8], rim = v[13], low = y + v[16], lr = r - 0.6;
        return Pieces{{Kind::RoundPolygon, {1, x, low - lr, x + lr, low, x, low + lr, x - lr, low}, 0}, box(x - s - rim, y, x + s + rim, v[7] + 1.7, 0), {Kind::RoundBox, {x - s, v[15], out + 1.5, v[14], 1}, 0},
            box(x - s, v[6], x + s, v[7], 1), box(x, v[9], out, v[10], 1), box(x, v[11], out, v[12], 1), {Kind::Polygon, {x, y - r, x + r, y, x, y + r, x - r, y}, 0},
            {Kind::Polygon, {x, y - g, x, y, x - g, y}, 2}, {Kind::Polygon, {x, y - g, x + g, y, x, y}, 1}, {Kind::Polygon, {x - g, y, x, y, x, y + g}, 1}, {Kind::Polygon, {x, y, x + g, y, x, y + g}, 3},
            box(x - gap, y - g - 1, x + gap, y + g + 1, 0), box(x - g - 1, y - gap, x + g + 1, y + gap, 0)};
    }};
    for (const double q : {0.48, 0.5})
        for (const double g : {0.2, 0.8}) {
            const double r = b.w() * q;
            p.starts.push_back({(b.l + b.r) / 2, b.t + r - g, r, r - 2.5, 0.5, b.w() * 0.1, b.t + 2 * r - 3, b.b - 2, b.x(0.8), b.y(0.73), b.y(0.8), b.y(0.86), b.y(0.94), 2, b.b, b.y(0.7), g});
        }
    return p;
}

// four blobs around a middle one, all of whole texels
Plan blobs(const Bounds& b) {
    const double c = (b.l + b.r) / 2;
    return {{{1.5, c * 0.6, c * 0.33, c * 0.47, c * 0.87, c * 0.2, c * 0.8, c}}, same(0.15, 8), [c](const Numbers& v) {
        Pieces out{box(c - v[0], c - v[1], c + v[0], c + v[1], 0), box(c - v[1], c - v[0], c + v[1], c + v[0], 0)};
        for (const size_t i : {2, 5}) {
            const double q = v[i], from = v[i + 1], to = v[i + 2];
            out.insert(out.end(), {box(c - q, c - to, c + q, c - from, 0), box(c - q, c + from, c + q, c + to, 0), box(c - to, c - q, c - from, c + q, 0), box(c + from, c - q, c + to, c + q, 0)});
        }
        return out;
    }};
}

// with a border; the picture cuts its tip
Plan kite(const Bounds& b) {
    return {{{(b.l + b.r) / 2, b.t - 3, b.w() / 2, b.y(0.7), b.w() * 0.15, b.b, b.y(0.25), b.w() * 0.27, b.y(0.7), b.y(0.92)}}, same(0.15, 10), [](const Numbers& v) {
        const double x = v[0];
        return Pieces{{Kind::Polygon, {x, v[1], x + v[2], v[3], x + v[4], v[5], x - v[4], v[5], x - v[2], v[3]}, 0}, {Kind::Polygon, {x, v[6], x + v[7], v[8], x, v[9], x - v[7], v[8]}, 1}};
    }, int(b.t)};
}

// the right part of a bar: a border, a slanted edge of four sides, a border, two shades inside
Plan bar(const Bounds& b, double h) {
    Plan p{{}, same(0.15, 16), [](const Numbers& v) {
        const double r = v[3], t = v[4], e = v[5], x = v[6], in = v[12];
        return Pieces{box(-kFar, v[1], v[0], v[2], 0), box(-kFar, t, r, e, 1), {Kind::Polygon, {r, t, x, v[7], x, v[8], r, e}, 2}, {Kind::Polygon, {-kFar, t, r, t, x, v[7], -kFar, v[7]}, 3},
            box(-kFar, v[10], v[9], v[11], 3), box(-kFar, v[10] + in, v[9] - in, v[11] - in, 4), box(-kFar, v[14], v[13], v[15], 5)};
    }};
    const double r = b.r;
    for (const double k : {0.0, 0.2}) p.starts.push_back({r, 3, h - 3, r - 2, h * 0.13, h * 0.88, r * k, h * 0.4, h * 0.62, r * 0.5, h * 0.25, h * 0.76, 1, r * 0.25, h * 0.32, h * 0.7});
    return p;
}

// the right end of a bar that runs to a point, with a slanted edge
Plan name_bar(const Bounds& b, double w, double h) {
    const double r = b.r;
    return {{{r, r - h * 0.4, h / 2, h * 0.42, r - 3, r - 3 - h * 0.33, h * 0.33, w * 0.4, h * 0.33, h * 0.63, w * 0.5, h * 0.55, w * 0.25, h * 0.55, w * 0.1, h * 0.37, w * 0.1}}, same(0.15, 17), [](const Numbers& v) {
        const double m = v[2], d = v[3], e = v[6], l = -kFar;
        return Pieces{{Kind::Polygon, {l, m - d, v[1], m - d, v[0], m, v[1], m + d, l, m + d}, 0}, {Kind::Polygon, {l, m - e, v[5], m - e, v[4], m, v[5], m + e, l, m + e}, 1}, box(l, v[8], v[7], v[9], 2),
            {Kind::Polygon, {l, m - e, v[5], m - e, v[4], m, v[10], v[11], v[12], v[13], v[14], v[15], l, v[15]}, 3}, {Kind::Polygon, {v[4], m, v[5], m + e, v[16], v[9], v[12], m}, 4}};
    }};
}

// The upper edge of a speech bubble: six strokes of a pen that cross each other, and what is below them.
std::optional<Plan> bubble_edge(const Drawing& d) {
    constexpr size_t kStrokes = 6;
    const double w = d.w;
    std::vector<Point> edge;
    for (int x = 0; x < d.w; x++)
        for (int y = 0; y < d.h; y++)
            if (const uint32_t t = d.texels[size_t(y) * d.w + x]; (t & 255) > 170 && t >> 24 > 128) {
                edge.push_back({x + 0.5, y - 2.0});
                break;
            }
    std::vector<Point> all, q;
    for (const double most : {1.0, 1.3, 1.6, 2.0, 2.5, 3.0}) {
        const std::vector<Point> c = corners(edge, most, false);
        all.clear();
        for (size_t i = 0; i < c.size(); i++)
            if (i + 1 == c.size() || c[i + 1][0] - c[i][0] > 4) all.push_back(c[i]);
        if (all.size() <= kStrokes + 1) break;
    }
    if (all.empty()) return {};
    for (const Point& p : all)
        if (!q.empty() && p[0] - q.back()[0] < 12 && std::abs(p[1] - q.back()[1]) < 1) q.back() = {(q.back()[0] + p[0]) / 2, (q.back()[1] + p[1]) / 2};  // one corner seen twice
        else q.push_back(p);
    if (q.size() == kStrokes + 1) q[0] = {q[0][0] - 3, q[0][1] + 4};
    else q.insert(q.begin(), {-8, 16.5});
    Numbers v{2.2}, step{0.1};
    for (size_t i = 0; i + 1 < q.size(); i++) {  // y = slope x + height, from one x to another
        const double slope = (q[i + 1][1] - q[i][1]) / std::max(q[i + 1][0] - q[i][0], 0.5);
        v.insert(v.end(), {slope, q[i][1] - slope * q[i][0], q[i][0] - 12 * (slope > -0.05), q[i + 1][0] + 12});
    }
    if (v.size() == 1 + 4 * (kStrokes - 1)) v.insert(v.end(), {0.65, -256, 404, 440});
    if (v.size() != 1 + 4 * kStrokes) return {};
    for (size_t i = 0; i < kStrokes; i++) step.insert(step.end(), {0.004, 0.2, 0.5, 0.5});
    return Plan{{v}, step, [w](const Numbers& v) {
        const auto at = [&](size_t i, size_t k) { return v[1 + 4 * i + k]; };
        const size_t last = kStrokes - 1;
        Numbers below{-30, at(0, 0) * -30 + at(0, 1)};
        for (size_t i = 0; i < last; i++) {
            const double apart = at(i, 0) - at(i + 1, 0), x = (at(i + 1, 1) - at(i, 1)) / (std::abs(apart) < 1e-9 ? 1e-9 : apart);
            below.insert(below.end(), {x, at(i, 0) * x + at(i, 1)});
        }
        below.insert(below.end(), {w + 30, at(last, 0) * (w + 30) + at(last, 1), w + 30, kFar, -30, kFar});
        Pieces out{{Kind::Polygon, below, 0}};
        for (size_t i = 0; i < kStrokes; i++) out.push_back({Kind::Line, {at(i, 2), at(i, 0) * at(i, 2) + at(i, 1), at(i, 3), at(i, 0) * at(i, 3) + at(i, 1), v[0]}, 1});
        return out;
    }};
}

// ---- the word

// A letter of straight strokes, as wide as they are upright and level; its corners are then found one by one.
Numbers capital(char c, double l, double r, double t, double b, double upright, double level) {
    const double m = (t + b) / 2, x = (l + r) / 2, u = upright, h = level;
    switch (c) {
    case 'I': return {l, t, r, t, r, b, l, b};
    case 'L': return {l, t, l + u, t, l + u, b - h, r, b - h, r, b, l, b};
    case 'T': return {l, t, r, t, r, t + h, x + u / 2, t + h, x + u / 2, b, x - u / 2, b, x - u / 2, t + h, l, t + h};
    case 'E': return {l, t, r, t, r, t + h, l + u, t + h, l + u, m - h / 2, r - u * 0.45, m - h / 2, r - u * 0.45, m + h / 2, l + u, m + h / 2, l + u, b - h, r, b - h, r, b, l, b};
    default: return {l, t, l + u, t, r - u, b - u * 1.6, r - u, t, r, t, r, b, r - u, b, l + u, t + u * 1.6, l + u, b, l, b};  // N
    }
}

// The G of the large letters, 0 to 1 across and down.
std::vector<Point> large_g(const Drawing& d) {
    constexpr int kX = 270, kY = 49;  // in it
    if (d.w <= kX || d.h <= kY) return {};
    const int w = d.w * kTimes, h = d.h * kTimes;
    std::vector<float> all(size_t(w) * h), soft(all.size());
    const auto weights = [](float t) {
        constexpr float a = -0.75f;
        const auto near = [](float x) { return ((a + 2) * x - (a + 3)) * x * x + 1; };
        const auto far = [](float x) { return ((a * x - 5 * a) * x + 8 * a) * x - 4 * a; };
        return std::array{far(t + 1), near(t), near(1 - t), far(2 - t)};
    };
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const float px = (float(x) + 0.5f) / kTimes - 0.5f, py = (float(y) + 0.5f) / kTimes - 0.5f;
            const int x0 = int(std::floor(px)), y0 = int(std::floor(py));
            const auto across = weights(px - float(x0)), down = weights(py - float(y0));
            for (int b = 0; b < 4; b++)
                for (int a = 0; a < 4; a++) all[size_t(y) * w + x] += across[size_t(a)] * down[size_t(b)] * float(d.texels[size_t(std::clamp(y0 + b - 1, 0, d.h - 1)) * d.w + std::clamp(x0 + a - 1, 0, d.w - 1)] >> 24);
        }
    constexpr int kReach = 12;
    float bell[2 * kReach + 1], sum = 0;
    for (int i = -kReach; i <= kReach; i++) sum += bell[i + kReach] = std::exp(-float(i * i) / 18);
    for (const bool across : {true, false}) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                float v = 0;
                for (int i = -kReach; i <= kReach; i++) v += bell[i + kReach] * all[size_t(across ? y : std::clamp(y + i, 0, h - 1)) * w + (across ? std::clamp(x + i, 0, w - 1) : x)];
                soft[size_t(y) * w + x] = v / sum;
            }
        std::swap(all, soft);
    }
    Mask letter(w, h);
    std::vector<std::pair<int, int>> todo{{kX * kTimes, kY * kTimes}};
    while (!todo.empty()) {
        const auto [x, y] = todo.back();
        todo.pop_back();
        if (x < 0 || y < 0 || x >= w || y >= h || letter.at(x, y) || all[size_t(y) * w + x] >= 128) continue;
        letter.at(x, y) = 1;
        todo.insert(todo.end(), {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}});
    }
    if (!letter.count()) return {};
    std::vector<Point> g = corners(edge_of(letter), 4, true);
    const auto [l, r] = std::ranges::minmax(g, {}, [](const Point& p) { return p[0]; });
    const auto [t, b] = std::ranges::minmax(g, {}, [](const Point& p) { return p[1]; });
    if (g.size() < 8 || r[0] - l[0] > w / 6.0) return {};  // the letters aren't apart
    const double x0 = l[0], y0 = t[1], wide = r[0] - l[0], high = b[1] - t[1];
    for (Point& p : g) p = {(p[0] - x0) / wide, (p[1] - y0) / high};
    return g;
}

std::vector<Layer> intelligent(const Drawing& d, const Drawing& letters) {
    constexpr std::string_view kWord = "INTELLIGENT";
    const std::vector<Point> g = large_g(letters);
    if (g.empty()) return {};
    // only how light it is
    Drawing light = d;
    std::vector<int> columns(static_cast<size_t>(d.w)), rows(static_cast<size_t>(d.h));
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++) {
            uint32_t& t = light.texels[size_t(y) * d.w + x];
            const uint32_t v = ((t & 255) * (t >> 24) + 127) / 255;
            t = 0xFF000000u | v * 0x010101u;
            columns[size_t(x)] += v > 140, rows[size_t(y)] += v > 140;
        }
    std::vector<std::pair<int, int>> found;
    for (int x = 0; x < d.w; x++)
        if (columns[size_t(x)]) {
            const int from = x;
            while (x < d.w && columns[size_t(x)]) x++;
            if (x - from > 2) found.push_back({from, x});
        }
    const auto written = [](int n) { return n > 8; };
    const auto first = std::ranges::find_if(rows, written);
    const auto last = std::find_if(rows.rbegin(), rows.rend(), written);
    if (found.size() != kWord.size() || first == rows.end()) return {};
    const double top = double(first - rows.begin()), bottom = double(rows.rend() - last);
    const auto cut = [&](int l, int t, int r, int b) {
        l = std::max(l, 0), t = std::max(t, 0), r = std::min(r, d.w), b = std::min(b, d.h);
        Drawing out{r - l, b - t, {}};
        for (int y = t; y < b; y++) out.texels.insert(out.texels.end(), &light.texels[size_t(y) * d.w + l], &light.texels[size_t(y) * d.w + l] + (r - l));
        return out;
    };
    std::vector<Numbers> forms;
    for (size_t i = 0; i < kWord.size(); i++) {
        const auto [from, to] = found[i];
        const bool is_g = kWord[i] == 'G';
        const int left = std::max(from - (is_g ? 3 : 2), 0), above = is_g ? std::max(int(top) - 3, 0) : 0;
        const auto on_ground = [](Numbers p) { return Pieces{{Kind::All, {}, 0}, {Kind::Polygon, std::move(p), 1}}; };
        Numbers form;
        if (is_g) {  // the large one, moved, stretched and slanted
            const auto placed = [&](const Numbers& v) {
                Numbers p;
                for (const Point& c : g) p.insert(p.end(), {v[0] + c[0] * (v[2] - v[0]) + v[4] * (c[1] - 0.5), v[1] + c[1] * (v[3] - v[1]) + v[5] * (c[0] - 0.5)});
                return p;
            };
            Tuner t(cut(left, above, to + 3, int(bottom) + 3), [&](const Numbers& v) { return on_ground(placed(v)); });
            form = placed(t.run({double(from - left), top - above, double(to - left), bottom - above, 0, 0}, same(0.15, 6), 25, 0.1).v);
        } else {
            Tuner t(cut(left, 0, to + 2, d.h), on_ground);
            double least = 1e18;
            for (const double upright : {3.8, 4.6})
                for (const double level : {3.4, 4.2}) {
                    const Numbers start = capital(kWord[i], from - left, to - left, top, bottom, upright, level);
                    if (Tuner::Result r = t.run(start, same(0.15, start.size()), 25, 0.1); r.cost < least) least = r.cost, form = std::move(r.v);
                }
        }
        for (size_t k = 0; k < form.size(); k++) form[k] += k % 2 ? above : left;
        forms.push_back(std::move(form));
    }
    // the dark around them: all as much larger, a little to the side
    Tuner t(d, [&](const Numbers& v) {
        Pieces out;
        for (const Numbers& f : forms) {
            Numbers p{v[0]};
            for (size_t k = 0; k < f.size(); k++) p.push_back(f[k] + v[1 + k % 2]);
            out.push_back({Kind::RoundPolygon, p, 0});
        }
        for (const Numbers& f : forms) out.push_back({Kind::Polygon, f, 1});
        return out;
    });
    const Numbers v = t.run({2.2, 0.4, 0.8}, same(0.15, 3), 25, 0.15).v;
    return t.layers(t.run(v, same(0.045, 3), 12, 0.08).v);
}

}  // namespace

std::vector<Layer> measure(const Drawing& d, Model model, const Drawing* letters) {
    if (model == Model::Intelligent) return letters ? intelligent(d, *letters) : std::vector<Layer>{};
    const std::optional<Bounds> b = bounds(d);
    if (!b) return {};
    // so much more than measured, where a thin part next to a texel's edge is seen too thick or too thin
    std::vector<std::pair<size_t, double>> more;
    bool whole = true;  // a measured place next to a whole texel is on it
    std::optional<Plan> p;
    switch (model) {
    case Model::Tile: p = tile(*b, d); break;
    case Model::Rings: p = rings(*b, 4), whole = false; break;
    case Model::Ring: p = rings(*b, 2), more = {{2, -0.2}, {5, 0.4}}; break;
    case Model::StarInStar: p = star(*b, false), more = {{2, -0.7}, {5, -0.85}}; break;
    case Model::HoleInStar: p = star(*b, true), more = {{5, 0.6}}; break;
    case Model::Crosshair: p = crosshair(*b), whole = false; break;
    case Model::Triangles: p = triangles(*b); break;
    case Model::Card: p = card(*b); break;
    case Model::QuarterFrame: p = quarter_frame(*b), whole = false; break;
    case Model::Plus: p = plus(*b); break;
    case Model::Key: p = key(*b); break;
    case Model::Kite: p = kite(*b); break;
    case Model::Bar: p = bar(*b, d.h); break;
    case Model::NameBar: p = name_bar(*b, d.w, d.h); break;
    case Model::Blobs: p = blobs(*b), whole = false; break;
    case Model::BubbleEdge: p = bubble_edge(d), more = {{0, 0.25}}, whole = false; break;
    case Model::Intelligent: break;
    }
    if (!p) return {};
    Tuner t(d, p->build, p->first_row);
    Tuner::Result best{{}, 1e18};
    for (const Numbers& start : p->starts)
        if (Tuner::Result r = t.run(start, p->step, 25, 0.15); r.cost < best.cost) best = std::move(r);
    if (best.v.empty()) return {};
    if (model == Model::Tile) {  // it was drawn on whole texels, its thin edge is one wide
        Numbers v = best.v;
        for (double& n : v) n = std::nearbyint(n);
        const double x = v[6], y = v[7];
        std::vector<Layer> out;
        double least = 1e18;
        for (int i = -1; i <= 2; i++)
            for (int j = -1; j <= 2; j++) {
                v[6] = x + i, v[7] = y + j, v[8] = v[6] + 1, v[9] = v[7] + 1;
                std::vector<Layer> now = t.layers(v);
                if (const double off = t.apart(now); off < least) least = off, out = std::move(now);
            }
        return out;
    }
    Numbers fine = p->step;
    for (double& s : fine) s *= 0.3;
    Numbers v = t.run(best.v, fine, 12, 0.08).v;
    if (whole)
        for (double& n : v)
            if (const double near = std::nearbyint(n); std::abs(n - near) < 0.12) n = near;
    for (const auto& [i, by] : more) v[i] += by;
    const Point middle{d.w / 2.0 - 0.5, d.w / 2.0 - 0.5};
    return t.layers(v, model == Model::Kite, model == Model::Blobs ? &middle : nullptr);
}

}  // namespace redraw
