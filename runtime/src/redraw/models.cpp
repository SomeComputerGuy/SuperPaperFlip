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

// A colour that changes across its shape: from the middle of its circle outwards, from its top down, or in some even way.
struct Run {
    int color;
    enum { Out, Down, Even } way;
    Numbers at{};  // where its colours are, 0 to 1 of the shape
};

struct Plan {
    std::vector<Numbers> starts;
    Numbers step;
    Build build;
    int first_row = 0;  // what is above doesn't count
    std::vector<Run> runs{};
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
    Tuner(const Drawing& d, Build build, int first_row = 0, std::vector<Run> runs = {}, const Stop& stop = {}) : stop_(stop), w_(d.w), h_(d.h), build_(std::move(build)), first_row_(first_row), runs_(std::move(runs)) {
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
                stop_if(stop_);
                Numbers a = v, b = v;
                a[i] += step[i], b[i] -= step[i];
                slope[i] = off(a);
                const std::vector<float> down = off(b);
                for (size_t k = 0; k < r.size(); k++) slope[i][k] = (slope[i][k] - down[k]) / 2;
            }
            std::vector<float> weight(r.size());
            for (size_t k = 0; k < r.size(); k++) weight[k] = float(1 / std::sqrt(1 + double(r[k]) * r[k] / (soft * soft)));
            // most numbers change a small part of the picture only
            std::vector<std::pair<size_t, size_t>> part;
            for (const std::vector<float>& s : slope) {
                const auto changed = [](float e) { return e != 0; };
                const auto last = std::find_if(s.rbegin(), s.rend(), changed);
                part.push_back({size_t(std::ranges::find_if(s, changed) - s.begin()), size_t(s.rend() - last)});
            }
            Numbers a(n * n), b(n);
            for (size_t i = 0; i < n; i++) {
                std::vector<float> row(r.size());
                for (size_t k = part[i].first; k < part[i].second; k++) row[k] = slope[i][k] * weight[k], b[i] -= double(row[k]) * r[k];
                for (size_t j = 0; j <= i; j++) {
                    double sum = 0;
                    for (size_t k = std::max(part[i].first, part[j].first); k < std::min(part[i].second, part[j].second); k++) sum += double(row[k] * slope[j][k]);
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
        const std::vector<Rgba> mixed = colors(parts, parts.size());
        std::vector<std::vector<float>> split = parts;
        add_runs(split, pieces);
        const std::vector<Rgba> of_runs = runs_.empty() ? std::vector<Rgba>{} : colors(split, parts.size());
        size_t next = parts.size();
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
            const auto run = std::ranges::find(runs_, int(c), &Run::color);
            if (run != runs_.end() && run->way != Run::Even) {
                f = place_of(*run, pieces);
                for (size_t i = 0; i < f.at.size(); i++) {
                    Rgba at_it{0, 0, 0, 255};
                    for (size_t k = 0; k < 3; k++) at_it[k] = std::clamp(of_runs[next + i][k] * 255, 0.0, 255.0);
                    f.colors.push_back(at_it);
                }
                next += f.at.size();
            } else if (light) f = falling_off(own, at, *light);
            else if ((shaded || run != runs_.end()) && own.size() >= 10) f = fill(own, at, false).filling;
            fillings.push_back(std::move(f));
        }
        std::vector<Layer> out;
        for (const Piece& p : pieces) out.push_back({{p.kind, p.p}, p.color == kHole ? Filling{'-', {}, {}, {}} : fillings[size_t(p.color)], false});
        return out;
    }

private:
    struct Area {
        int left, top, right, bottom;
    };

    // Grows by where two covers are not the same.
    static void add_difference(Area& area, const Cover& a, const Cover& b) {
        const auto at = [](const Cover& c, int x, int y) { return x < c.left || x >= c.right || y < c.top || y >= c.bottom ? 0.0f : c.part[size_t(y - c.top) * size_t(c.right - c.left) + size_t(x - c.left)]; };
        const int left = std::min(a.left, b.left), right = std::max(a.right, b.right);
        for (int y = std::min(a.top, b.top); y < std::max(a.bottom, b.bottom); y++) {
            int from = left, to = right;
            while (from < to && at(a, from, y) == at(b, from, y)) from++;
            if (from == to) continue;
            while (at(a, to - 1, y) == at(b, to - 1, y)) to--;
            area = {std::min(area.left, from), std::min(area.top, y), std::max(area.right, to), std::max(area.bottom, y + 1)};
        }
    }

    // How much of each texel each colour has.
    std::vector<std::vector<float>> parts_of(const Pieces& pieces) {
        int n = 0;
        for (const Piece& p : pieces) n = std::max(n, p.color + 1);
        const bool some = !keep_ && kept_.size() == pieces.size();  // only what differs from the kept ones is laid again
        std::vector<Cover> made(pieces.size());
        std::vector<const Cover*> covers;
        Area area = some ? Area{w_ * kTimes, h_ * kTimes, 0, 0} : Area{0, 0, w_ * kTimes, h_ * kTimes};
        for (size_t i = 0; i < pieces.size(); i++) {
            const Piece& p = pieces[i];
            if (some && kept_[i].first == p.p) {
                covers.push_back(&kept_[i].second);
                continue;
            }
            made[i] = cover({p.kind, p.p}, w_, h_);
            covers.push_back(&made[i]);
            if (some) add_difference(area, kept_[i].second, made[i]);
        }
        std::vector<std::vector<float>> out = some ? kept_parts_ : std::vector<std::vector<float>>(size_t(n), std::vector<float>(texels_.size()));
        area = {area.left / kTimes * kTimes, area.top / kTimes * kTimes, (area.right + kTimes - 1) / kTimes * kTimes, (area.bottom + kTimes - 1) / kTimes * kTimes};
        if (area.left < area.right && area.top < area.bottom) {
            const size_t across = size_t(area.right - area.left), down = size_t(area.bottom - area.top);
            std::vector<std::vector<float>> sheet(size_t(n), std::vector<float>(across * down));
            for (size_t i = 0; i < pieces.size(); i++) {
                const Cover& c = *covers[i];
                const int left = std::max(c.left, area.left), right = std::min(c.right, area.right);
                if (left >= right) continue;
                const size_t width = size_t(right - left);
                for (int y = std::max(c.top, area.top); y < std::min(c.bottom, area.bottom); y++) {
                    const float* const from = &c.part[size_t(y - c.top) * size_t(c.right - c.left) + size_t(left - c.left)];
                    for (size_t k = 0; k < sheet.size(); k++) {
                        float* const to = &sheet[k][size_t(y - area.top) * across + size_t(left - area.left)];
                        if (int(k) == pieces[i].color)
                            for (size_t x = 0; x < width; x++) to[x] = to[x] * (1 - from[x]) + from[x];
                        else
                            for (size_t x = 0; x < width; x++) to[x] *= 1 - from[x];
                    }
                }
            }
            for (size_t k = 0; k < sheet.size(); k++)
                for (size_t y = 0; y < down; y++)
                    for (size_t x = 0; x < across; x += kTimes) {
                        const float* const from = &sheet[k][y * across + x];
                        float& to = out[k][(size_t(area.top) + y) / kTimes * size_t(w_) + (size_t(area.left) + x) / kTimes];
                        if (y % kTimes == 0) to = 0;
                        to += (from[0] + from[1] + from[2] + from[3]) / (kTimes * kTimes);
                    }
        }
        if (keep_) {
            kept_.clear();
            for (size_t i = 0; i < pieces.size(); i++) kept_.push_back({pieces[i].p, std::move(made[i])});
            kept_parts_ = out;
        }
        return out;
    }

    // Where a run begins and how long it is.
    static Filling place_of(const Run& run, const Pieces& pieces) {
        const Piece& p = *std::ranges::find(pieces, run.color, &Piece::color);
        if (run.way == Run::Out) return {'r', {p.p[0], p.p[1], p.p[2], p.p[2]}, run.at, {}};
        double top = 1e9, bottom = -1e9;
        if (p.kind == Kind::Oval) top = p.p[1] - p.p[3], bottom = p.p[1] + p.p[3];
        else
            for (size_t i = 1; i < p.p.size(); i += 2) top = std::min(top, p.p[i]), bottom = std::max(bottom, p.p[i]);
        Filling f{'l', {kPi / 2}, {}, {}};
        for (const double a : run.at) f.at.push_back(top + (bottom - top) * a);
        return f;
    }

    // Splits a part among the colours of its run; of an even one there are how it changes across, down and from the middle outwards.
    void add_runs(std::vector<std::vector<float>>& parts, const Pieces& pieces) const {
        for (const Run& run : runs_) {
            const std::vector<float> whole = parts[size_t(run.color)];
            const size_t n = run.way == Run::Even ? 3 : run.at.size(), first = parts.size();
            parts.resize(first + n, std::vector<float>(whole.size()));
            const Filling f = run.way == Run::Even ? Filling{} : place_of(run, pieces);
            for (size_t t = 0; t < whole.size(); t++) {
                if (whole[t] == 0) continue;
                const double x = int(t) % w_ + 0.5, y = int(t) / w_ + 0.5;
                if (run.way == Run::Even) {
                    const double a = x / w_ - 0.5, b = y / h_ - 0.5;
                    parts[first][t] = float(whole[t] * a), parts[first + 1][t] = float(whole[t] * b), parts[first + 2][t] = float(whole[t] * (a * a + b * b));
                    continue;
                }
                const double at = std::clamp(run.way == Run::Out ? std::hypot(x - f.from[0], y - f.from[1]) / f.from[2] : y, f.at.front(), f.at.back());
                size_t i = 0;
                while (i + 2 < n && f.at[i + 1] < at) i++;
                const double part = (at - f.at[i]) / (f.at[i + 1] - f.at[i]);
                parts[first + i][t] = float(whole[t] * (1 - part)), parts[first + i + 1][t] = float(whole[t] * part);
            }
            if (run.way != Run::Even) std::ranges::fill(parts[size_t(run.color)], 0.0f);
        }
    }

    // `plain`: so many are colours, the rest their runs.
    std::vector<Rgba> colors(const std::vector<std::vector<float>>& parts, size_t plain) const {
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
                for (size_t k = 0; k < 3; k++) out[i][k] = plain == n ? std::clamp(b[i * 3 + k], 0.0, 1.0) : b[i * 3 + k];
        }
        return out;
    }

    std::vector<float> off(const Numbers& v) {
        const Pieces pieces = build_(v);
        std::vector<std::vector<float>> parts = parts_of(pieces);
        const size_t plain = parts.size();
        add_runs(parts, pieces);
        const std::vector<Rgba> c = colors(parts, plain);
        std::vector<char> alpha(parts.size(), 1);  // how an even run changes is no part of its own
        size_t next = plain;
        for (const Run& run : runs_) {
            if (run.way == Run::Even) std::fill_n(&alpha[next], 3, char(0));
            next += run.way == Run::Even ? 3 : run.at.size();
        }
        std::vector<float> out;
        out.reserve(texels_.size() * 4);
        for (size_t t = size_t(first_row_) * w_; t < texels_.size(); t++) {
            std::array<float, 4> sum{};
            for (size_t i = 0; i < parts.size(); i++) {
                for (size_t k = 0; k < 3; k++) sum[k] += parts[i][t] * float(c[i][k]);
                if (alpha[i]) sum[3] += parts[i][t];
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

    Stop stop_;
    int w_, h_;
    Build build_;
    int first_row_;
    std::vector<Run> runs_;
    std::vector<std::array<float, 4>> texels_;
    bool keep_ = false;
    std::vector<std::pair<Numbers, Cover>> kept_;
    std::vector<std::vector<float>> kept_parts_;  // what they made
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

// ---- signs, buttons and plain parts

Numbers placed(const Bounds& b, const Numbers& at) {
    Numbers out;
    for (size_t i = 0; i < at.size(); i += 2) out.insert(out.end(), {b.x(at[i]), b.y(at[i + 1])});
    return out;
}

// A sign with a rim and the same once more below it as its shadow: `at` are the corners of the sign in its bounds.
Plan sign(const Bounds& b, const Numbers& at) {
    const size_t n = at.size();
    Plan p{{}, same(0.15, 2 * n + 4), [n](const Numbers& v) {
        Numbers rim{v[2 * n]}, shadow{v[2 * n + 1]};
        for (size_t i = 0; i < n; i++) rim.push_back(v[i]), shadow.push_back(v[i] + v[2 * n + 2 + i % 2]);
        return Pieces{{Kind::RoundPolygon, shadow, 0}, {Kind::RoundPolygon, rim, 1}, {Kind::Polygon, part(v, n, n), 2}};
    }};
    for (const double q : {0.0, 1.0}) {
        const Bounds in{b.l + 2, b.t + 2, b.r - 3 - q, b.b - 3 - q};
        Numbers v = placed({b.l + 1, b.t + 1, b.r - 2 - q, b.b - 2 - q}, at);
        const Numbers inner = placed(in, at);
        v.insert(v.end(), inner.begin(), inner.end());
        v.insert(v.end(), {1, 1, 1 + q, 1 + q});
        p.starts.push_back(v);
    }
    return p;
}

// upright, the same on both sides, with two rims; its inside runs from one colour to another
Plan arrow(const Bounds& b) {
    Plan p{{}, same(0.15, 28), [](const Numbers& v) {
        Pieces out;
        const double x = v[0];
        for (int i = 0; i < 3; i++) {
            const double* const q = &v[size_t(1 + 9 * i)];  // the tip, then wing, its lower corner, where the stem begins, the stem's end
            out.push_back({Kind::Polygon, {x, q[0], x + q[1], q[2], x + q[3], q[4], x + q[5], q[6], x + q[7], q[8], x - q[7], q[8], x - q[5], q[6], x - q[3], q[4], x - q[1], q[2]}, i});
        }
        return out;
    }, 0, {{2, Run::Down, {0.15, 0.32, 0.48, 0.65, 0.82, 0.98}}}};
    const double half = b.w() / 2;
    for (const double rim : {2.5, 3.5}) {
        Numbers v{(b.l + b.r) / 2};
        for (int i = 0; i < 3; i++) {
            const double in = rim * i;
            v.insert(v.end(), {b.t + in * 1.4, half - in * 1.4, b.y(0.5), half * 0.47, b.y(0.67) - in * 1.2, half * 0.33 - in * 0.45, b.y(0.6) - in * 1.3, half * 0.38 - in * 0.8, b.b - in});
        }
        p.starts.push_back(v);
    }
    return p;
}

// round, with a dark rim and a light spot
Plan button(const Bounds& b) {
    Plan p{{}, same(0.1, 7), [](const Numbers& v) { return Pieces{circle(v[0], v[1], v[2], 0), circle(v[0], v[1], v[3], 1), circle(v[4], v[5], v[2] * 0.35, 2)}; }, 0, {{1, Run::Out, {0.45, 0.67, 0.9}}, {2, Run::Out, {0, 0.5, 0.77, 1}}}};
    const double x = (b.l + b.r) / 2, y = (b.t + b.b) / 2, r = (b.w() + b.h()) / 4;
    for (const double k : {0.25, 0.35}) p.starts.push_back({x, y, r, r * 0.82, x - r * 0.35, y - r * 0.35, r * k});
    return p;
}

// four ovals in each other; the innermost runs from light to dark
Plan ball(const Bounds& b) {
    const double x = (b.l + b.r) / 2, y = (b.t + b.b) / 2, w = b.w() / 2, h = b.h() / 2;
    return {{{x, y, w, h, y, w * 0.955, h * 0.957, y - h * 0.04, w * 0.955, h * 0.92, y - h * 0.035, w * 0.875, h * 0.855}}, same(0.15, 13), [](const Numbers& v) {
        Pieces out;
        for (size_t i = 0; i < 4; i++) out.push_back({Kind::Oval, {v[0], v[1 + 3 * i], v[2 + 3 * i], v[3 + 3 * i]}, int(i)});
        return out;
    }, 0, {{3, Run::Down, {0, 0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1}}}};
}

// two dark blades across each other, a light bar on each
Plan two_blades(const Bounds& b) {
    Plan p{{}, same(0.15, 24), [](const Numbers& v) {
        return Pieces{{Kind::Polygon, part(v, 0, 8), 0}, {Kind::Polygon, part(v, 8, 8), 0}, box(v[16], v[17], v[18], v[19], 1), {Kind::Polygon, {v[20], v[21], v[22], v[23], v[22], v[23] + v[18] - v[16], v[20], v[21] + v[18] - v[16]}, 1}};
    }};
    for (const double q : {0.25, 0.32}) {
        Numbers v = placed(b, {q, 0, 1 - q, 0, 1 - q, 1, q, 1, 0, q, 1, q, 1, 1 - q, 0, 1 - q});
        v.insert(v.end(), {b.x(0.42), b.y(0.15), b.x(0.58), b.y(0.85), b.x(0.15), b.y(0.42), b.x(0.85), b.y(0.42)});
        p.starts.push_back(v);
    }
    return p;
}

// a bent line and a wide one below it, from side to side
Plan chevrons(const Drawing& d) {
    const double w = d.w, h = d.h;
    return {{{w / 2, h * 0.54, 1, 2.2, w / 2, h * 0.9, h, 1}}, {0.15, 0.15, 0.01, 0.15, 0.15, 0.15, 0.15, 0.01}, [w](const Numbers& v) {
        const double far = w;
        return Pieces{{Kind::Angle, {v[0] - far, v[1] - far * v[2], v[0], v[1], v[0] + far, v[1] - far * v[2], v[3]}, 0},
            {Kind::Polygon, {v[4] - far, v[5] - far * v[7], v[4], v[5], v[4] + far, v[5] - far * v[7], v[4] + far, v[6] - far * v[7], v[4], v[6], v[4] - far, v[6] - far * v[7]}, 0}};
    }};
}

// level ones from side to side: two edges, each a dark line with a lighter one
Plan stripes(const Drawing& d) {
    const double h = d.h;
    return {{{2, 3, 4.3, h - 3, h - 2, h - 0.7, h + 2}, {2, 3, 4.3, h - 3, h - 2, h - 0.7, h + 0.5}}, same(0.1, 7), [](const Numbers& v) {
        const auto level = [](double from, double to, int color) { return box(-kFar, from, kFar, to, color); };
        return Pieces{{Kind::All, {}, 0}, level(v[3], v[6], 1), level(v[0], v[1], 2), level(v[1], v[2], 3), level(v[4], v[5], 2)};
    }};
}

Plan slab(const Bounds& b) {
    return {{{b.l, b.t, b.r, b.b, b.h() * 0.2}, {b.l, b.t, b.r, b.b, b.h() * 0.35}}, same(0.15, 5), [](const Numbers& v) { return Pieces{{Kind::RoundBox, v, 0}}; }};
}

// all of it but a quarter of an oval around the upper left corner
Plan glow(const Drawing& d) {
    return {{{0, 0, double(d.w), double(d.h)}}, same(0.15, 4), [](const Numbers& v) { return Pieces{{Kind::All, {}, 0}, {Kind::Oval, v, kHole}}; }, 0, {{0, Run::Even}}};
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

std::vector<Layer> intelligent(const Drawing& d, const Drawing& letters, const Stop& stop) {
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
            Tuner t(cut(left, above, to + 3, int(bottom) + 3), [&](const Numbers& v) { return on_ground(placed(v)); }, 0, {}, stop);
            form = placed(t.run({double(from - left), top - above, double(to - left), bottom - above, 0, 0}, same(0.15, 6), 25, 0.1).v);
        } else {
            Tuner t(cut(left, 0, to + 2, d.h), on_ground, 0, {}, stop);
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
    }, 0, {}, stop);
    const Numbers v = t.run({2.2, 0.4, 0.8}, same(0.15, 3), 25, 0.15).v;
    return t.layers(t.run(v, same(0.045, 3), 12, 0.08).v);
}

}  // namespace

std::vector<Layer> measure(const Drawing& d, Model model, const Drawing* letters, const Stop& stop) {
    if (model == Model::Intelligent) return letters ? intelligent(d, *letters, stop) : std::vector<Layer>{};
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
    case Model::Check: p = sign(*b, {0, 0.38, 0.13, 0.2, 0.41, 0.6, 0.86, 0, 1, 0.16, 0.42, 1}), whole = false; break;
    case Model::CrossMark: p = sign(*b, {0, 0.23, 0.28, 0, 0.5, 0.26, 0.72, 0, 1, 0.27, 0.73, 0.5, 1, 0.73, 0.72, 1, 0.5, 0.72, 0.16, 1, 0, 0.7, 0.28, 0.48}), whole = false; break;
    case Model::Arrow: p = arrow(*b); break;
    case Model::Button: p = button(*b), whole = false; break;
    case Model::Ball: p = ball(*b), whole = false; break;
    case Model::TwoBlades: p = two_blades(*b), whole = false; break;
    case Model::Chevrons: p = chevrons(d), whole = false; break;
    case Model::Stripes: p = stripes(d); break;
    case Model::Slab: p = slab(*b); break;
    case Model::Glow: p = glow(d), whole = false; break;
    }
    if (!p) return {};
    Tuner t(d, p->build, p->first_row, p->runs, stop);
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
