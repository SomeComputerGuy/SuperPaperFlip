#include "fitter.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <utility>

namespace redraw {
namespace {

constexpr double kPi = std::numbers::pi;
using Texel = std::array<float, 4>;  // colours times opacity, 0 to 255
using Numbers = std::vector<double>;

struct Source {
    int w, h;
    std::vector<Texel> texels;
    std::vector<Rgba> straight;
    const Stop& stop;
};

double apart(const Texel& a, const Texel& b) {
    float most = 0;
    for (size_t k = 0; k < 4; k++) most = std::max(most, std::abs(a[k] - b[k]));
    return most;
}

double median(std::vector<double> v) {
    const size_t half = v.size() / 2;
    std::ranges::nth_element(v, v.begin() + std::ptrdiff_t(half));
    return v.size() % 2 ? v[half] : (v[half] + *std::max_element(v.begin(), v.begin() + std::ptrdiff_t(half))) / 2;
}

double percentile(std::vector<double> v, double part) {
    std::ranges::sort(v);
    const double at = part * double(v.size() - 1);
    const size_t i = size_t(at);
    return v[i] + (v[std::min(i + 1, v.size() - 1)] - v[i]) * (at - double(i));
}

template <class F>
Mask mask(int w, int h, F&& f) {
    Mask m(w, h);
    for (size_t i = 0; i < m.on.size(); i++) m.on[i] = f(i);
    return m;
}

Mask wider(const Mask& m, bool corners) {
    Mask out = m;
    for (int y = 0; y < m.h; y++)
        for (int x = 0; x < m.w; x++)
            if (m.at(x, y))
                for (int b = std::max(y - 1, 0); b <= std::min(y + 1, m.h - 1); b++)
                    for (int a = std::max(x - 1, 0); a <= std::min(x + 1, m.w - 1); a++)
                        if (corners || a == x || b == y) out.at(a, b) = 1;
    return out;
}

Mask inverse(Mask m) {
    for (uint8_t& v : m.on) v = !v;
    return m;
}

// without the texels at its edge; the picture's edge is none
Mask narrower(const Mask& m) { return inverse(wider(inverse(m), false)); }

Mask filled_in(const Mask& m) {
    Mask out(m.w, m.h, true);
    std::vector<std::pair<int, int>> todo;
    const auto add = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= m.w || y >= m.h || m.at(x, y) || !out.at(x, y)) return;
        out.at(x, y) = 0;
        todo.push_back({x, y});
    };
    for (int x = 0; x < m.w; x++) add(x, 0), add(x, m.h - 1);
    for (int y = 0; y < m.h; y++) add(0, y), add(m.w - 1, y);
    while (!todo.empty()) {
        const auto [x, y] = todo.back();
        todo.pop_back();
        add(x - 1, y), add(x + 1, y), add(x, y - 1), add(x, y + 1);
    }
    return out;
}

// ---- areas

struct Mixed {
    int a = -1, b = -1;  // the two areas a texel is of
    double part = 0;     // how much of it is b
};

struct Areas {
    std::vector<int> of;  // each texel's
    std::vector<Mixed> mixed;
    int count = 0;
};

// Neighbours that are alike belong together. Those that only touch at a corner have to be nearly the same: thin slanted lines.
std::vector<int> connected(const Source& s, double limit, int& count) {
    std::vector<int> to(s.texels.size());
    std::iota(to.begin(), to.end(), 0);
    const auto root = [&](int i) {
        while (to[size_t(i)] != i) i = to[size_t(i)] = to[size_t(to[size_t(i)])];
        return i;
    };
    const auto join = [&](int i, int j, double most) {
        if (apart(s.texels[size_t(i)], s.texels[size_t(j)]) >= most) return;
        i = root(i), j = root(j);
        to[size_t(std::max(i, j))] = std::min(i, j);
    };
    for (int y = 0; y < s.h; y++)
        for (int x = 0; x < s.w; x++) {
            const int i = y * s.w + x;
            if (x) join(i, i - 1, limit);
            if (y) join(i, i - s.w, limit);
            if (x && y) join(i, i - s.w - 1, std::min(limit, 10.0));
            if (x + 1 < s.w && y) join(i, i - s.w + 1, std::min(limit, 10.0));
        }
    std::vector<int> number(to.size(), -1);
    count = 0;
    for (int i = 0; i < int(to.size()); i++) {
        const int r = root(i);
        if (number[size_t(r)] < 0) number[size_t(r)] = count++;
        number[size_t(i)] = number[size_t(r)];
    }
    return number;
}

Areas areas(const Source& s, double limit, int thick) {
    int n = 0;
    const std::vector<int> all = connected(s, limit, n);
    std::vector<std::vector<int>> texels(static_cast<size_t>(n));
    for (int i = 0; i < int(all.size()); i++) texels[size_t(all[size_t(i)])].push_back(i);
    std::vector<int> order(static_cast<size_t>(n));
    std::iota(order.begin(), order.end(), 0);
    std::ranges::stable_sort(order, std::greater{}, [&](int k) { return texels[size_t(k)].size(); });
    std::vector<uint8_t> core(static_cast<size_t>(n));
    const auto label = [&](int x, int y) { return all[size_t(std::clamp(y, 0, s.h - 1)) * s.w + std::clamp(x, 0, s.w - 1)]; };
    for (const int k : order) {
        if (texels[size_t(k)].size() < 12) break;
        core[size_t(k)] = std::ranges::any_of(texels[size_t(k)], [&](int i) {
            const int x = i % s.w, y = i / s.w, more = thick > 2;
            for (int b = -1; b <= more; b++)
                for (int a = -1; a <= more; a++)
                    if (label(x + a, y + b) != k) return false;
            return true;
        });
    }
    if (std::ranges::none_of(core, [](uint8_t c) { return c; })) core[size_t(order[0])] = 1;

    // a few texels along the clear outside whose colour is off: what is left of an old background
    std::vector<int> fringe(static_cast<size_t>(n), -1);
    const Mask out = mask(s.w, s.h, [&](size_t i) { return s.texels[i][3] < 20; });
    Mask edge = wider(out, true);
    for (size_t i = 0; i < edge.on.size(); i++) edge.on[i] = edge.on[i] && !out.on[i];
    size_t fringes = 0;
    for (const int k : order) {
        const auto& t = texels[size_t(k)];
        if (core[size_t(k)] || t.size() > 8 || !std::ranges::all_of(t, [&](int i) { return edge.on[size_t(i)]; })) continue;
        std::set<int> beside;
        for (const int i : t)
            for (int b = -1; b <= 1; b++)
                for (int a = -1; a <= 1; a++)
                    if (const int j = label(i % s.w + a, i / s.w + b); core[size_t(j)]) beside.insert(j);
        for (const int j : beside) {
            double alpha = 0;
            for (const int i : texels[size_t(j)]) alpha += s.texels[size_t(i)][3];
            if (alpha / double(texels[size_t(j)].size()) <= 200) continue;
            fringe[size_t(k)] = j;
            fringes += t.size();
            break;
        }
    }
    if (double(fringes) > 0.4 * double(std::max<size_t>(edge.count(), 1))) std::ranges::fill(fringe, -1);

    // the colour of an area near a place, as it may be shaded: of the nearest texels
    const auto color = [&](int k, int x, int y) {
        constexpr size_t kNear = 12;
        std::vector<std::pair<int, int>> near;
        for (const int i : texels[size_t(k)]) near.push_back({(i % s.w - x) * (i % s.w - x) + (i / s.w - y) * (i / s.w - y), i});
        const size_t count = std::min(near.size(), kNear);
        std::partial_sort(near.begin(), near.begin() + std::ptrdiff_t(count), near.end());
        Texel c;
        for (size_t v = 0; v < 4; v++) {
            std::vector<double> all_of_them;
            for (size_t i = 0; i < count; i++) all_of_them.push_back(s.texels[size_t(near[i].second)][v]);
            c[v] = float(median(std::move(all_of_them)));
        }
        return c;
    };
    std::vector<std::optional<Mixed>> mix(all.size());
    for (const int k : order) {
        const auto& t = texels[size_t(k)];
        if (core[size_t(k)]) continue;
        if (const int f = fringe[size_t(k)]; f >= 0) {
            for (const int i : t) mix[size_t(i)] = Mixed{f, f, 0};
            continue;
        }
        if (t.size() > 400) {
            core[size_t(k)] = 1;
            continue;
        }
        std::vector<Mixed> found;
        size_t bad = 0;
        for (const int i : t) {
            const int x = i % s.w, y = i / s.w;
            std::set<int> near;
            for (int b = std::max(y - thick, 0); b <= std::min(y + thick, s.h - 1); b++)
                for (int a = std::max(x - thick, 0); a <= std::min(x + thick, s.w - 1); a++)
                    if (core[size_t(label(a, b))]) near.insert(label(a, b));
            std::vector<std::pair<int, Texel>> colors;
            for (const int j : near) colors.push_back({j, color(j, x, y)});
            const Texel& p = s.texels[size_t(i)];
            double least = 1e9;
            Mixed best{0, 0, 0};
            for (size_t a = 0; a < colors.size(); a++) {
                if (const double e = apart(p, colors[a].second); e < least) least = e, best = {colors[a].first, colors[a].first, 0};
                for (size_t b = a + 1; b < colors.size(); b++) {
                    double far = 0, along = 0;
                    for (size_t v = 0; v < 4; v++) {
                        const double d = colors[b].second[v] - colors[a].second[v];
                        far += d * d, along += (p[v] - colors[a].second[v]) * d;
                    }
                    if (far < 100) continue;
                    const double part = std::clamp(along / far, 0.0, 1.0);
                    double e = 0;
                    for (size_t v = 0; v < 4; v++) e = std::max(e, std::abs(p[v] - colors[a].second[v] - part * (colors[b].second[v] - colors[a].second[v])));
                    if (e + 2 < least) least = e + 2, best = {colors[a].first, colors[b].first, part};
                }
            }
            found.push_back(best);
            bad += least > 34;
        }
        if (double(bad) > 0.3 * double(t.size())) core[size_t(k)] = 1;
        else
            for (size_t i = 0; i < t.size(); i++) mix[size_t(t[i])] = found[i];
    }
    Areas result;
    std::vector<int> number(static_cast<size_t>(n), -1);
    for (size_t k = 0; k < size_t(n); k++)
        if (core[k]) number[k] = result.count++;
    result.of.resize(all.size()), result.mixed.resize(all.size());
    for (size_t i = 0; i < all.size(); i++) {
        result.of[i] = number[size_t(all[i])];
        if (!mix[i]) continue;
        const int a = number[size_t(mix[i]->a)], b = number[size_t(mix[i]->b)];
        result.of[i] = mix[i]->part < 0.5 ? a : b;
        if (a != b) result.mixed[i] = {a, b, mix[i]->part};
    }
    const std::vector<int> known = result.of;
    for (int i = 0; i < int(known.size()); i++) {
        if (known[size_t(i)] >= 0) continue;
        int least = 1 << 30;
        for (int j = 0; j < int(known.size()); j++) {
            const int dx = j % s.w - i % s.w, dy = j / s.w - i / s.w;
            if (known[size_t(j)] >= 0 && dx * dx + dy * dy < least) least = dx * dx + dy * dy, result.of[size_t(i)] = known[size_t(j)];
        }
    }
    return result;
}

// ---- one shape

// Which part of each texel a shape should have, and how much each counts.
class Goal {
public:
    // `hard`: a texel there is all or nothing
    Goal(const std::vector<float>& want, const std::vector<float>& weight, const Mask& hard, const Stop& stop) : stop(stop), w(hard.w), h(hard.h), mask(w, h) {
        for (size_t i = 0; i < want.size(); i++) mask.on[i] = want[i] > 0.5f;
        const Mask a = wider(wider(mask, true), true), b = wider(wider(inverse(mask), true), true);
        std::vector<size_t> near, far;
        for (size_t i = 0; i < want.size(); i++)
            if (weight[i] > 0) (a.on[i] && b.on[i] ? near : far).push_back(i);
        constexpr size_t kNear = 1600;
        const size_t every = (near.size() + kNear - 1) / kNear, step = std::max<size_t>(1, size_t(std::sqrt(double(far.size()) / 500)));
        std::vector<std::pair<size_t, float>> taken;
        for (size_t i = 0; i < near.size(); i += std::max<size_t>(every, 1)) taken.push_back({near[i], weight[near[i]] * float(std::max<size_t>(every, 1))});
        for (const size_t i : far)
            if (i % size_t(w) % step == step / 2 && i / size_t(w) % step == step / 2) taken.push_back({i, weight[i] * float(step * step)});
        for (const auto& [i, much] : taken) {
            x_.push_back(float(i % size_t(w)) + 0.5f), y_.push_back(float(i / size_t(w)) + 0.5f);
            want_.push_back(want[i]), weight_.push_back(much), root_.push_back(std::sqrt(std::min(much, 4.0f))), hard_.push_back(hard.on[i]);
        }
        const Mask ring = wider(mask, false);
        size_t around = 0;
        all = box = true;
        left = w, top = h, right = bottom = 0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const size_t i = size_t(y) * w + x;
                around += ring.on[i] && !mask.on[i] && weight[i] > 0;
                all = all && (mask.on[i] || !(weight[i] > 0));
                if (mask.on[i]) left = std::min(left, x), right = std::max(right, x + 1), top = std::min(top, y), bottom = std::max(bottom, y + 1);
            }
        for (int y = top; y < bottom; y++)
            for (int x = left; x < right; x++) box = box && (mask.at(x, y) || !(weight[size_t(y) * w + x] > 0));
        per_number = 0.30 + 0.006 * double(std::max<size_t>(around, 4));
    }

    size_t size() const { return x_.size(); }

    void off(const Form& f, std::vector<float>& out) const {
        out.resize(size());
        outside(f, x_.data(), y_.data(), size(), out.data());
        for (size_t i = 0; i < size(); i++) {
            const float d = out[i], e = std::min(std::max(0.5f - d, 0.0f), 1.0f) - want_[i];
            const float pull = want_[i] > 0.5f ? -std::min(std::max(d - 0.5f, 0.0f), 3.0f) : std::min(std::max(-d - 0.5f, 0.0f), 3.0f);
            const float more = std::max(std::abs(e) - 0.5f, 0.0f) * 1.6f, soft = (e < 0 ? -more : more) + 0.12f * e;
            out[i] = ((hard_[i] ? soft : e) + 0.25f * pull) * root_[i];
        }
    }

    double score(const Form& f) const {
        thread_local std::vector<float> d;
        d.resize(size());
        outside(f, x_.data(), y_.data(), size(), d.data());
        double sum = 0;
        for (size_t i = 0; i < size(); i++) {
            const float a = std::abs(std::min(std::max(0.5f - d[i], 0.0f), 1.0f) - want_[i]);
            const float v = std::min(hard_[i] ? std::max(a - 0.5f, 0.0f) * 2 + 0.06f * a : a, 1.0f);
            sum += double(v * v * weight_[i]);
        }
        return sum;
    }

    const Stop& stop;
    const int w, h;
    Mask mask;
    int left, top, right, bottom;
    bool all, box;
    double per_number;  // what each number of a shape costs

private:
    std::vector<float> x_, y_, want_, weight_, root_;
    std::vector<uint8_t> hard_;
};

// Gauss-Newton with wide steps, as a cover is flat between the texels.
Form fitted(const Goal& g, Form f) {
    constexpr double kSoft = 0.6;
    const Numbers step = steps(f);
    const size_t n = f.p.size(), count = g.size();
    std::vector<float> r, up, down, next;
    std::vector<std::vector<float>> slope(n, std::vector<float>(count));
    std::vector<float> weight(count);
    const auto cost = [&](const std::vector<float>& v) {
        double sum = 0;
        for (const float e : v) sum += double(e * e) / std::sqrt(1 + double(e * e) / (kSoft * kSoft));
        return sum;
    };
    g.off(f, r);
    double now = cost(r), hold = 0.05;
    for (int round = 0; round < 14; round++) {
        for (size_t i = 0; i < n; i++) {
            stop_if(g.stop);
            Form a = f, b = f;
            a.p[i] += step[i], b.p[i] -= step[i];
            g.off(a, up), g.off(b, down);
            const float by = float(1 / (2 * step[i]));
            for (size_t k = 0; k < count; k++) slope[i][k] = (up[k] - down[k]) * by;
        }
        for (size_t k = 0; k < count; k++) weight[k] = 1 / std::sqrt(1 + r[k] * r[k] / float(kSoft * kSoft));
        Numbers a(n * n), b(n);
        for (size_t i = 0; i < n; i++) {
            for (size_t j = 0; j <= i; j++) {
                float sum = 0;
                for (size_t k = 0; k < count; k++) sum += slope[i][k] * slope[j][k] * weight[k];
                a[i * n + j] = a[j * n + i] = double(sum);
            }
            float sum = 0;
            for (size_t k = 0; k < count; k++) sum += slope[i][k] * r[k] * weight[k];
            b[i] = -double(sum);
        }
        bool done = true;
        for (int tries = 0; tries < 5; tries++, hold *= 4) {
            Numbers m = a, d = b;
            for (size_t i = 0; i < n; i++) m[i * n + i] += hold * (a[i * n + i] + 1e-3);
            if (!solved(std::move(m), d, n)) continue;
            Form q = f;
            for (size_t i = 0; i < n; i++) q.p[i] += std::clamp(d[i], -16 * step[i], 16 * step[i]);
            g.off(q, next);
            const double c = cost(next);
            if (!(c < now - 1e-6)) continue;
            done = now - c < 1e-3 * std::max(now, 0.01);
            f = std::move(q), std::swap(r, next), now = c, hold = std::max(hold / 3, 1e-4);
            break;
        }
        if (done) break;
    }
    return f;
}

double turn(const Point& a, const Point& b, const Point& c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); }

std::vector<Point> hull(std::vector<Point> p) {
    std::ranges::sort(p);
    std::vector<Point> out;
    for (int side = 0; side < 2; side++) {
        const size_t start = out.size();
        for (const Point& q : p) {
            while (out.size() >= start + 2 && turn(out[out.size() - 2], out.back(), q) <= 0) out.pop_back();
            out.push_back(q);
        }
        out.pop_back();
        std::ranges::reverse(p);
    }
    return out;
}

double area(const std::vector<Point>& p) {
    double sum = 0;
    for (size_t i = 0; i < p.size(); i++) sum += p[i][0] * p[(i + 1) % p.size()][1] - p[(i + 1) % p.size()][0] * p[i][1];
    return std::abs(sum) / 2;
}

// Polygons for a mask, by their number of corners.
std::map<size_t, std::vector<Point>> polygons(const Mask& m) {
    constexpr int kFine = 4, kBeside = 2, kReach = 8;
    constexpr size_t kMost = 12;
    const int w = (m.w + 2 * kBeside) * kFine, h = (m.h + 2 * kBeside) * kFine;
    std::vector<float> all(size_t(w) * h), soft(all.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int a = x / kFine - kBeside, b = y / kFine - kBeside;
            all[size_t(y) * w + x] = a >= 0 && b >= 0 && a < m.w && b < m.h && m.at(a, b);
        }
    float weight[2 * kReach + 1], sum = 0;
    for (int i = -kReach; i <= kReach; i++) sum += weight[i + kReach] = std::exp(-float(i * i) / 8);
    for (const bool across : {true, false}) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                float v = 0;
                for (int i = -kReach; i <= kReach; i++) {
                    const int a = across ? std::clamp(x + i, 0, w - 1) : x, b = across ? y : std::clamp(y + i, 0, h - 1);
                    v += weight[i + kReach] * all[size_t(b) * w + a];
                }
                soft[size_t(y) * w + x] = v / sum;
            }
        std::swap(all, soft);
    }
    const std::vector<Point> line = edge_of(mask(w, h, [&](size_t i) { return all[i] > 0.5f; }));
    std::map<size_t, std::vector<Point>> out;
    if (line.empty()) return out;
    for (const double most : {1.2, 1.8, 2.5, 3.2, 4.0, 5.0, 6.5, 8.0, 10.0, 13.0, 17.0}) {
        std::vector<Point> q = corners(line, most, true);
        if (q.size() < 3 || q.size() > kMost || out.contains(q.size())) continue;
        for (Point& p : q)
            for (double& v : p) v = v / kFine + 0.125 - kBeside;
        out[q.size()] = std::move(q);
    }
    if (out.empty()) return out;
    for (std::vector<Point> q = out.rbegin()->second; q.size() > 3;) {  // without the corner that matters least
        size_t least = 0;
        double size = 1e18;
        for (size_t i = 0; i < q.size(); i++)
            if (const double a = std::abs(turn(q[(i + q.size() - 1) % q.size()], q[i], q[(i + 1) % q.size()])); a < size) size = a, least = i;
        q.erase(q.begin() + std::ptrdiff_t(least));
        out.try_emplace(q.size(), q);
    }
    return out;
}

// How far each texel of a mask is from the nearest that is not in it; what is beside the picture isn't.
std::vector<double> depth(const Mask& m) {
    const int w = m.w + 2, h = m.h + 2;
    std::vector<int> column(size_t(w) * h);
    for (int x = 0; x < w; x++)
        for (const bool downwards : {true, false}) {
            int far = 0;
            for (int i = 0; i < h; i++) {
                const int y = downwards ? i : h - 1 - i;
                far = x && y && x <= m.w && y <= m.h && m.at(x - 1, y - 1) ? far + 1 : 0;
                int& c = column[size_t(y) * w + x];
                c = downwards ? far : std::min(c, far);
            }
        }
    std::vector<double> out(m.on.size());
    for (int y = 0; y < m.h; y++)
        for (int x = 0; x < m.w; x++) {
            int least = 1 << 30;
            for (int a = 0; a < w; a++) {
                const int c = column[size_t(y + 1) * w + a];
                least = std::min(least, (a - x - 1) * (a - x - 1) + c * c);
            }
            out[size_t(y) * m.w + x] = std::sqrt(double(least));
        }
    return out;
}

// The shapes to begin with.
std::vector<Form> starts(const Goal& g) {
    const Mask& m = g.mask;
    const double l = g.left, t = g.top, r = g.right, b = g.bottom, bw = r - l, bh = b - t;
    std::vector<double> xs, ys;
    for (int y = 0; y < m.h; y++)
        for (int x = 0; x < m.w; x++)
            if (m.at(x, y)) xs.push_back(x), ys.push_back(y);
    const double count = double(xs.size()), cx = std::reduce(xs.begin(), xs.end()) / count + 0.5, cy = std::reduce(ys.begin(), ys.end()) / count + 0.5;
    std::vector<Form> out;
    const auto add = [&](Kind k, Numbers p) { out.push_back({k, std::move(p)}); };
    // what touches the picture's edge may go on outside
    const bool at_left = l == 0, at_top = t == 0, at_right = r == m.w, at_bottom = b == m.h;
    const double L = l - 3 * at_left, T = t - 3 * at_top, R = r + 3 * at_right, B = b + 3 * at_bottom;
    add(Kind::Box, {L, T, R, B});
    for (const double f : {0.12, 0.3, 0.48}) add(Kind::RoundBox, {L, T, R, B, f * std::min(R - L, B - T)});
    // ovals, also those of which the picture has a half or a quarter
    std::vector<Point> across{{(l + r) / 2, bw / 2}}, down{{(t + b) / 2, bh / 2}};
    if (at_right) across.push_back({r, bw});
    if (at_left) across.push_back({l, bw});
    if (at_bottom) down.push_back({b, bh});
    if (at_top) down.push_back({t, bh});
    for (const Point& x : across)
        for (const Point& y : down) {
            add(Kind::Oval, {x[0], y[0], x[1], y[1]});
            if (x[1] / y[1] > 0.7 && x[1] / y[1] < 1.42) add(Kind::Circle, {x[0], y[0], (x[1] + y[1]) / 2});
        }
    double xx = 1, xy = 0, yy = 1;
    if (count > 2) {
        xx = yy = 0;
        for (size_t i = 0; i < xs.size(); i++) {
            const double dx = xs[i] + 0.5 - cx, dy = ys[i] + 0.5 - cy;
            xx += dx * dx / (count - 1), xy += dx * dy / (count - 1), yy += dy * dy / (count - 1);
        }
    }
    const double middle = (xx + yy) / 2 + 0.083, half = std::hypot((xx - yy) / 2, xy), angle = std::atan2(2 * xy, xx - yy) / 2;
    const double sa = std::sqrt(std::max(middle + half, 0.1)), sb = std::sqrt(std::max(middle - half, 0.1));
    if (sa / sb > 1.12) add(Kind::TurnedOval, {cx, cy, 2 * sa, 2 * sb, angle});
    if (sa / sb > 1.6) {
        const double long_ = std::max(1.73 * sa - sb, 0.1);
        add(Kind::Line, {cx - std::cos(angle) * long_, cy - std::sin(angle) * long_, cx + std::cos(angle) * long_, cy + std::sin(angle) * long_, 1.73 * sb});
    }
    // the smallest box around it
    std::vector<Point> all;
    for (size_t i = 0; i < xs.size(); i++) all.push_back({xs[i], ys[i]});
    const std::vector<Point> around = all.size() > 2 ? hull(all) : all;
    double least = 1e18, ba = 0, bx = 0, by = 0, ww = 0, hh = 0;
    for (size_t i = 0; i < around.size() && around.size() > 2; i++) {
        const Point &p = around[i], &q = around[(i + 1) % around.size()];
        const double a = std::atan2(q[1] - p[1], q[0] - p[0]), c = std::cos(a), s = std::sin(a);
        double u0 = 1e18, u1 = -1e18, v0 = 1e18, v1 = -1e18;
        for (const Point& k : around) {
            const double u = k[0] * c + k[1] * s, v = k[1] * c - k[0] * s;
            u0 = std::min(u0, u), u1 = std::max(u1, u), v0 = std::min(v0, v), v1 = std::max(v1, v);
        }
        if ((u1 - u0) * (v1 - v0) >= least) continue;
        least = (u1 - u0) * (v1 - v0), ba = a, ww = u1 - u0, hh = v1 - v0;
        bx = (u0 + u1) / 2 * c - (v0 + v1) / 2 * s, by = (u0 + u1) / 2 * s + (v0 + v1) / 2 * c;
    }
    const double off_level = std::abs(ba - std::round(ba / (kPi / 2)) * kPi / 2);
    if (off_level > 0.02 && std::min(ww, hh) > 1)
        for (const double round : {0.5, 0.25 * std::min(ww, hh)}) add(Kind::TurnedBox, {bx + 0.5, by + 0.5, (ww + 0.7) / 2, (hh + 0.7) / 2, round, ba});
    if (count > 20) {  // an oval with one straight side
        const double mx = (l + r) / 2, my = (t + b) / 2;
        add(Kind::CutOval, {mx, b, bw / 2, bh, kPi / 2, 0}), add(Kind::CutOval, {mx, t, bw / 2, bh, -kPi / 2, 0});
        add(Kind::CutOval, {r, my, bw, bh / 2, 0, 0}), add(Kind::CutOval, {l, my, bw, bh / 2, kPi, 0});
        add(Kind::CutOval, {mx, t + bh * 0.6, bw / 2, bh * 0.6, kPi / 2, bh * 0.4}), add(Kind::CutOval, {mx, b - bh * 0.6, bw / 2, bh * 0.6, -kPi / 2, bh * 0.4});
        for (int k = 0; k < 4; k++) add(Kind::CutOval, {cx, cy, bw / 2, bh / 2, kPi / 4 + k * kPi / 2, 0.3 * std::min(bw, bh)});
    }
    for (const auto& [n, q] : polygons(m)) {
        Numbers p;
        Point c{};
        for (const Point& v : q) p.insert(p.end(), v.begin(), v.end()), c[0] += v[0] / double(n), c[1] += v[1] / double(n);
        add(Kind::Polygon, p);
        if (n > 8) continue;
        Numbers round{1.2};
        for (const Point& v : q) {
            const double in = 1 - 1.6 / std::max(std::hypot(v[0] - c[0], v[1] - c[1]), 3.0);
            round.push_back(c[0] + (v[0] - c[0]) * in), round.push_back(c[1] + (v[1] - c[1]) * in);
        }
        add(Kind::RoundPolygon, round);
    }
    if (bw / bh > 0.7 && bw / bh < 1.42 && count > 40 && !at_left && !at_top && !at_right && !at_bottom) {
        const double size = std::max(bw, bh) / 2;
        for (const double q : {0.45, 0.7}) add(Kind::Star5, {cx, cy, size * 1.05, q, 0, 0.3});
        add(Kind::Star5, {cx, cy, size * 0.9, 0.6, 0, 1.5}), add(Kind::Star4, {cx, cy, size, 0.45, 0, 0.1});
    }
    // strokes: much of the box is empty
    std::vector<Point> squares;
    for (const Point& p : around)
        for (int k = 0; k < 4; k++) squares.push_back({p[0] + k % 2, p[1] + k / 2});
    if (count / std::max(1.0, area(hull(squares))) >= 0.88 || count <= 8) return out;
    const std::vector<double> deep = depth(m);
    std::vector<double> inside;
    for (size_t i = 0; i < deep.size(); i++)
        if (m.on[i]) inside.push_back(deep[i]);
    const double hw = std::max(0.6, percentile(inside, 0.85) - 0.3), mx = (l + r) / 2, my = (t + b) / 2, in = 1 - hw / std::max(bw, bh) * 2;
    const std::array<double, 6> bends[] = {{r, t, l, my, r, b}, {l, t, r, my, l, b}, {l, t, mx, b, r, t}, {l, b, mx, t, r, b}};
    for (const auto& v : bends) {
        Numbers p;
        for (size_t i = 0; i < 6; i++) p.push_back(i % 2 ? my + (v[i] - my) * in : mx + (v[i] - mx) * in);
        p.push_back(hw);
        add(Kind::Angle, p);
    }
    add(Kind::Cross, {l + hw, t + hw, r - hw, b - hw, l + hw, b - hw, r - hw, t + hw, hw});
    add(Kind::Cross, {l + hw, my, r - hw, my, mx, t + hw, mx, b - hw, hw});
    // an arc: the circle through its middle line
    Numbers a(9), c(3);
    size_t deepest = 0;
    for (int y = 0; y < m.h; y++)
        for (int x = 0; x < m.w; x++) {
            if (!m.at(x, y) || deep[size_t(y) * m.w + x] < hw * 0.75) continue;
            const double u = x + 0.5 - cx, v = y + 0.5 - cy, row[3] = {2 * u, 2 * v, 1};
            for (size_t i = 0; i < 3; i++) {
                for (size_t j = 0; j < 3; j++) a[3 * i + j] += row[i] * row[j];
                c[i] += row[i] * (u * u + v * v);
            }
            deepest++;
        }
    if (deepest <= 4 || !solved(a, c, 3)) return out;
    const double radius = std::sqrt(std::max(c[2] + c[0] * c[0] + c[1] * c[1], 1.0)), ax = c[0] + cx, ay = c[1] + cy;
    if (radius >= 4 * std::max(m.w, m.h)) return out;
    double sines = 0, cosines = 0;
    std::vector<double> angles;
    for (size_t i = 0; i < xs.size(); i++) {
        angles.push_back(std::atan2(ys[i] + 0.5 - ay, xs[i] + 0.5 - ax));
        sines += std::sin(angles.back()), cosines += std::cos(angles.back());
    }
    const double mid = std::atan2(sines, cosines);
    for (double& v : angles) v = std::abs(std::remainder(v - mid, 2 * kPi));
    add(Kind::Arc, {ax, ay, radius, mid, std::max(0.05, percentile(angles, 0.98) - hw / radius), hw});
    return out;
}

// Round numbers where they fit as well, sides that are alike, circles whose middle lies on the picture's edge.
Form tidied(const Goal& g, Form f) {
    const double before = g.score(f), most = before + 0.12 + 0.02 * before;
    const auto take = [&](const Numbers& p, double extra = 0) {
        const Form q{f.kind, p};
        if (g.score(q) > most + extra) return false;
        f = q;
        return true;
    };
    const auto near = [](double v, double grid) { return grid > 0 ? std::nearbyint(v / grid) * grid : v; };
    Numbers& p = f.p;
    const auto with = [&](size_t i, double v) {
        Numbers q = p;
        q[i] = v;
        return q;
    };
    const Kind k = f.kind;
    if (k == Kind::TurnedBox || k == Kind::TurnedOval) {
        const size_t i = k == Kind::TurnedBox ? 5 : 4;
        if (const double v = near(p[i], kPi / 2); std::abs(v - p[i]) < 0.12) take(with(i, v));
    }
    if (k == Kind::CutOval) take(with(4, near(p[4], kPi / 2)));
    if (k == Kind::Oval || k == Kind::Circle || k == Kind::CutOval || k == Kind::TurnedOval)
        for (size_t i = 0; i < 2; i++)
            for (const double e : {0.0, double(i ? g.h : g.w)})
                if (const double d = std::abs(p[i] - e); d > 0 && d < 0.8) take(with(i, e), 0.3 + g.per_number);
    if (k == Kind::Box || k == Kind::RoundBox) {
        bool done = false;
        for (const double grid : {1.0, 0.5, 0.25}) {
            Numbers q = p;
            for (size_t i = 0; i < 4; i++) q[i] = near(q[i], grid);
            if ((done = take(q))) break;
        }
        for (size_t i = 0; i < 4 && !done; i++)
            for (const double grid : {1.0, 0.5, 0.25})
                if (take(with(i, near(p[i], grid)))) break;
    }
    if (k == Kind::Polygon || k == Kind::RoundPolygon) {
        const size_t o = k == Kind::RoundPolygon, n = (p.size() - o) / 2;
        const auto v = [&](size_t i, size_t axis) { return p[o + 2 * i + axis]; };
        for (size_t axis = 0; axis < 2; axis++) {  // left and right alike, or up and down
            double low = 1e18, high = -1e18, sum = 0, count = 0;
            for (size_t i = 0; i < n; i++) low = std::min(low, v(i, axis)), high = std::max(high, v(i, axis));
            double c = (low + high) / 2;
            for (size_t i = 0; i < n; i++)
                for (size_t j = 0; j < n; j++)
                    if (std::abs(v(i, 1 - axis) - v(j, 1 - axis)) < 0.7 && std::abs((v(i, axis) + v(j, axis)) / 2 - c) < 0.7) sum += (v(i, axis) + v(j, axis)) / 2, count++;
            if (count > 0) c = sum / count;
            Numbers q = p;
            bool alike = true;
            for (size_t i = 0; i < n && alike; i++) {
                Point m{v(i, 0), v(i, 1)};
                m[axis] = 2 * c - m[axis];
                size_t j = 0;
                double least = 1e18;
                for (size_t e = 0; e < n; e++)
                    if (const double d = std::hypot(v(e, 0) - m[0], v(e, 1) - m[1]); d < least) least = d, j = e;
                alike = least <= 0.9;
                for (size_t e = 0; e < 2; e++) q[o + 2 * i + e] = (v(i, e) + (e == axis ? 2 * c - v(j, e) : v(j, e))) / 2;
            }
            if (alike) take(q, 0.4);
        }
        for (size_t i = 0; i < n; i++)
            for (size_t axis = 0; axis < 2; axis++) {
                const size_t j = (i + 1) % n;
                if (std::abs(v(i, axis) - v(j, axis)) >= 0.6 || std::abs(v(i, 1 - axis) - v(j, 1 - axis)) <= 1.5) continue;
                const double c = (v(i, axis) + v(j, axis)) / 2;
                for (const double grid : {1.0, 0.5, 0.25, 0.0}) {
                    Numbers q = p;
                    q[o + 2 * i + axis] = q[o + 2 * j + axis] = near(c, grid);
                    if (take(q, 0.1)) break;
                }
            }
    }
    if (k == Kind::Line)
        for (size_t i = 0; i < 2; i++)
            if (std::abs(p[i] - p[i + 2]) < 0.7) {
                Numbers q = p;
                q[i] = q[i + 2] = std::nearbyint((p[i] + p[i + 2]) * 2) / 4;
                take(q, 0.2);
            }
    if ((k == Kind::Star4 || k == Kind::Star5) && std::abs(p[4]) < 0.12) take(with(4, 0), 0.3);
    if (k == Kind::Oval || k == Kind::Circle)
        for (size_t i = 0; i < p.size(); i++)
            for (const double grid : {0.5, 0.25})
                if (take(with(i, near(p[i], grid)), -0.08)) break;
    return f;
}

struct Found {
    double cost;  // of what doesn't fit and of its numbers
    Form form;
    double score;
};

Found find(const Goal& g) {
    if (g.all) return {0, {Kind::All, {}}, 0};
    const auto cost = [&](const Form& f) {
        const double extra = f.kind == Kind::RoundPolygon ? 1.5 : f.kind == Kind::CutOval ? 1 : f.kind == Kind::Arc || f.kind == Kind::OvalBox ? 0.5 : 0;
        return g.per_number * double(f.p.size()) + extra;
    };
    if (g.box) {  // whole texels
        Form f{Kind::Box, {g.left - 2.0 * (g.left == 0), g.top - 2.0 * (g.top == 0), g.right + 2.0 * (g.right == g.w), g.bottom + 2.0 * (g.bottom == g.h)}};
        if (g.score(f) > 0.6) f = tidied(g, fitted(g, std::move(f)));
        const double s = g.score(f);
        return {s + 4 * g.per_number, f, s};
    }
    struct Start {
        double score, cost;
        Form form;
        double all() const { return score + cost; }
    };
    std::vector<Start> all, kept;
    for (Form& f : starts(g)) {
        const double s = g.score(f), c = cost(f);
        all.push_back({s, c, std::move(f)});
    }
    std::ranges::stable_sort(all, {}, &Start::all);
    size_t more = 0;
    for (size_t i = 0; i < all.size(); i++) {
        const Kind k = all[i].form.kind;
        const bool usual = k == Kind::Box || k == Kind::RoundBox || k == Kind::Oval || k == Kind::Circle || k == Kind::Star5 || k == Kind::Polygon;
        if (i < 9 || (usual && more++ < 7)) kept.push_back(std::move(all[i]));
    }
    std::ranges::stable_sort(kept, {}, [&](const Start& s) { return std::pair{s.cost > g.per_number * 6.5, s.all()}; });
    std::vector<Found> results;
    double low = 1e18;
    const auto add = [&](Form f) {
        const double s = g.score(f), c = s + cost(f);
        results.push_back({c, std::move(f), s});
        low = std::min(low, c);
    };
    for (Start& s : kept) {
        if (s.cost >= low) continue;
        Form f = fitted(g, std::move(s.form));
        if (f.kind == Kind::RoundBox && f.p[4] < 0.15) f = {Kind::Box, {f.p.begin(), f.p.begin() + 4}};
        add(std::move(f));
    }
    if (const Found best = *std::ranges::min_element(results, {}, &Found::cost); best.form.kind == Kind::RoundBox && best.score > 0.4) {  // other corners
        const Numbers& p = best.form.p;
        const double r = p[4], sizes[3][2] = {{r * 1.2, r}, {r, r * 1.2}, {(p[2] - p[0]) * 0.4, (p[3] - p[1]) * 0.4}};
        for (const auto& s : sizes) add(fitted(g, {Kind::OvalBox, {p[0], p[1], p[2], p[3], s[0], s[1]}}));
    }
    std::ranges::stable_sort(results, {}, &Found::cost);
    std::optional<Found> out;
    for (size_t i = 0; i < std::min<size_t>(results.size(), 3); i++) {
        Form f = tidied(g, std::move(results[i].form));
        const double s = g.score(f), c = s + cost(f);
        if (!out || c < out->cost) out = Found{c, std::move(f), s};
    }
    return *out;
}

// ---- its colour

Filled filled_as(const Source& s, const Mask& m, Kind kind) {
    std::vector<Rgba> colors;
    std::vector<Point> at;
    for (int y = 0; y < m.h; y++)
        for (int x = 0; x < m.w; x++)
            if (m.at(x, y)) colors.push_back(s.straight[size_t(y) * m.w + x]), at.push_back({x + 0.5, y + 0.5});
    return fill(colors, at, kind == Kind::Box || kind == Kind::RoundBox || kind == Kind::All || kind == Kind::Polygon);
}

// ---- the whole picture

struct Match {
    double off = 0, mean = 0;
    int bad = 0;
};

// How well layers explain the texels. One agrees when its colour is among those of its place, 1/4 texel to each side.
Match match(const Source& s, const Sheet& sheet) {
    const std::vector<Texel> small = shrunk(sheet);
    const int w = s.w * kTimes, h = s.h * kTimes;
    Match m;
    for (int y = 0; y < s.h; y++)
        for (int x = 0; x < s.w; x++) {
            const Texel& t = s.texels[size_t(y) * s.w + x];
            Texel mean = small[size_t(y) * s.w + x];
            for (float& v : mean) v *= 255;
            const double plain = apart(mean, t);
            m.mean += plain;
            m.off += 0.15 * std::clamp((plain - 24) / 60, 0.0, 1.0);
            if (plain <= 10) continue;
            Texel low, high;
            low.fill(1e9f), high.fill(-1e9f);
            for (int b = -1; b <= kTimes; b++)
                for (int a = -1; a <= kTimes; a++) {
                    const Texel& v = sheet.all[size_t(std::clamp(y * kTimes + b, 0, h - 1)) * w + std::clamp(x * kTimes + a, 0, w - 1)];
                    for (size_t k = 0; k < 4; k++) low[k] = std::min(low[k], v[k] * 255), high[k] = std::max(high[k], v[k] * 255);
                }
            double beyond = 0;
            for (size_t k = 0; k < 4; k++) beyond = std::max({beyond, double(low[k] - t[k]), double(t[k] - high[k])});
            const double d = std::min(plain, beyond + 6);
            m.off += std::clamp((d - 10) / 40, 0.0, 1.0);
            m.bad += d > 36;
        }
    m.mean /= double(s.texels.size());
    return m;
}

Match match(const Source& s, const std::vector<Layer>& layers) {
    std::vector<Cover> covers;
    for (const Layer& l : layers) covers.push_back(cover(l.form, s.w, s.h));
    return match(s, lay(layers, covers, s.w, s.h));
}

struct Built {
    std::vector<Layer> layers;
    std::vector<double> costs, off;  // of each
    double cost = 0;
};

// `ground`: the areas that lie below all others and take the whole picture
std::optional<Built> build(const Source& s, const Areas& areas, const std::vector<int>& ground) {
    constexpr size_t kMost = 70;
    const size_t n = size_t(areas.count), count = areas.of.size();
    const auto size = [&](size_t i) { return areas.of[i]; };
    std::vector<uint8_t> clear(n), below(n);
    for (const int g : ground) below[size_t(g)] = 1;
    std::vector<double> alpha(n), texels(n);
    for (size_t i = 0; i < count; i++) alpha[size_t(size(i))] += s.texels[i][3], texels[size_t(size(i))]++;
    for (size_t k = 0; k < n; k++) clear[k] = texels[k] > 0 && alpha[k] / texels[k] < 20;
    const auto of = [&](int k) { return mask(s.w, s.h, [&](size_t i) { return areas.of[i] == k; }); };
    const Mask mixed = mask(s.w, s.h, [&](size_t i) { return areas.mixed[i].a >= 0 && areas.mixed[i].part > 0.08 && areas.mixed[i].part < 0.92; });
    const bool any_mixed = mixed.count() > 0;
    struct Part {
        int area;
        Mask whole;
        size_t size;
    };
    std::vector<Part> parts;
    for (size_t k = 0; k < n; k++)
        if (!below[k] && texels[k] > 0) {
            Mask whole = filled_in(of(int(k)));
            const size_t all = whole.count();
            parts.push_back({int(k), std::move(whole), all});
        }
    std::ranges::stable_sort(parts, std::greater{}, &Part::size);
    if (parts.size() > kMost) return {};
    Built out;
    const auto add = [&](Form form, Filled f, double cost) {
        double opaque = 0;
        for (const Rgba& c : f.filling.colors) opaque += c[3] / double(f.filling.colors.size());
        const bool instead = f.filling.kind != '-' && opaque < 250 && form.kind != Kind::All;
        out.layers.push_back({std::move(form), std::move(f.filling), instead});
        out.costs.push_back(cost), out.off.push_back(f.off);
    };
    const Mask bottom = mask(s.w, s.h, [&](size_t i) { return below[size_t(areas.of[i])] && !clear[size_t(areas.of[i])] && !mixed.on[i]; });
    if (bottom.count()) {
        const Mask inner = narrower(bottom);
        add({Kind::All, {}}, filled_as(s, inner.count() > 8 ? inner : bottom, Kind::All), 0);
    }
    std::vector<uint8_t> later(n);
    for (const Part& p : parts) later[size_t(p.area)] = 1;
    for (const Part& p : parts) {
        const int k = p.area;
        later[size_t(k)] = 0;
        const Mask own = of(k), around = wider(own, true);
        std::vector<float> want(count), weight(count, 1.0f);
        Mask hard(s.w, s.h, true);
        for (size_t i = 0; i < count; i++) {
            const Mixed& m = areas.mixed[i];
            const bool whole = p.whole.on[i], is_later = later[size_t(areas.of[i])];
            want[i] = m.a == k ? float(1 - m.part) : m.b == k ? float(m.part) : own.on[i];
            if (whole && !own.on[i]) want[i] = 1;
            if (is_later && !whole) {
                weight[i] = 0;
                if (around.on[i]) want[i] = 1, weight[i] = 0.3f;
            }
            if (m.a != k && m.b != k) continue;
            // a mixture with a later one is all inside; with an earlier one it keeps its part
            if (later[size_t(m.a == k ? m.b : m.a)]) want[i] = 1, weight[i] = whole ? 1.0f : 0.3f;
            else hard.on[i] = 0;
        }
        if (any_mixed) hard = narrower(hard);
        if (std::ranges::none_of(want, [](float v) { return v > 0.5f; })) continue;
        Found f = find(Goal(want, weight, hard, s.stop));
        out.cost += f.cost;
        Filled filled{{'-', {}, {}, {}}, 0};
        if (!clear[size_t(k)]) {
            const Mask within = narrower(p.whole), others = wider(mask(s.w, s.h, [&](size_t i) { return p.whole.on[i] && !own.on[i]; }), false);
            Mask pure = mask(s.w, s.h, [&](size_t i) { return own.on[i] && !mixed.on[i]; });
            const Mask inner = mask(s.w, s.h, [&](size_t i) { return pure.on[i] && within.on[i] && !others.on[i]; });
            if (double(inner.count()) >= std::max(3.0, 0.25 * double(pure.count()))) pure = inner;
            filled = filled_as(s, pure.count() ? pure : own, f.form.kind);
        }
        add(std::move(f.form), std::move(filled), f.cost);
    }
    return out;
}

// All numbers of all layers once more, together, against the texels.
void refine(const Source& s, std::vector<Layer>& layers, double held) {
    constexpr double kSoft = 0.15;
    struct Number {
        size_t layer;
        double step;
        std::function<double&(Layer&)> of;
        bool color;
    };
    std::vector<Number> numbers;
    for (size_t l = 0; l < layers.size(); l++) {
        const Numbers step = steps(layers[l].form);
        for (size_t i = 0; i < step.size(); i++) numbers.push_back({l, step[i] * 0.8, [i](Layer& t) -> double& { return t.form.p[i]; }, false});
        for (size_t i = 0; i < layers[l].filling.colors.size(); i++)
            for (size_t k = 0; k < 3; k++) numbers.push_back({l, 6, [i, k](Layer& t) -> double& { return t.filling.colors[i][k]; }, true});
    }
    const size_t n = numbers.size(), texels = s.texels.size();
    std::vector<Cover> covers;
    for (const Layer& l : layers) covers.push_back(cover(l.form, s.w, s.h));
    const auto off = [&](const std::vector<Layer>& all, const std::vector<Cover>& c, const Numbers& moved) {
        const std::vector<Texel> small = shrunk(lay(all, c, s.w, s.h));
        std::vector<float> r;
        r.reserve(texels * 4 + n);
        for (size_t i = 0; i < texels; i++)
            for (size_t k = 0; k < 4; k++) r.push_back(small[i][k] - s.texels[i][k] / 255);
        for (const double m : moved) r.push_back(float(held * m));
        return r;
    };
    const auto cost = [](const std::vector<float>& r) {
        double sum = 0;
        for (const float e : r) sum += std::sqrt(1 + double(e * e) / (kSoft * kSoft)) - 1;
        return sum;
    };
    const auto change = [&](std::vector<Layer>& all, std::vector<Cover>& c, size_t i, double by) {
        double& v = numbers[i].of(all[numbers[i].layer]);
        v += by;
        if (numbers[i].color) v = std::clamp(v, 0.0, 255.0);
        else c[numbers[i].layer] = cover(all[numbers[i].layer].form, s.w, s.h);
    };
    Numbers moved(n);
    std::vector<float> r = off(layers, covers, moved);
    double now = cost(r), hold = 0.01;
    for (int round = 0; round < 8; round++) {
        std::vector<std::vector<std::pair<uint32_t, float>>> slope(n);
        for (size_t i = 0; i < n; i++) {
            stop_if(s.stop);
            std::vector<float> side[2];
            for (const int up : {0, 1}) {
                std::vector<Layer> all = layers;
                std::vector<Cover> c = covers;
                change(all, c, i, up ? numbers[i].step : -numbers[i].step);
                Numbers m = moved;
                m[i] += up ? 1 : -1;
                side[up] = off(all, c, m);
            }
            for (size_t k = 0; k < r.size(); k++)
                if (const float d = (side[1][k] - side[0][k]) / 2; d != 0) slope[i].push_back({uint32_t(k), d});
        }
        std::vector<float> weight(r.size());
        for (size_t k = 0; k < r.size(); k++) weight[k] = 1 / (1 + r[k] * r[k] / float(kSoft * kSoft));  // less than the cost says: what does not fit is left alone
        Numbers a(n * n), b(n);
        std::vector<float> row(r.size());
        for (size_t i = 0; i < n; i++) {
            std::ranges::fill(row, 0.0f);
            for (const auto& [k, v] : slope[i]) row[k] = v * weight[k], b[i] -= double(v * weight[k] * r[k]);
            for (size_t j = 0; j <= i; j++) {
                double sum = 0;
                for (const auto& [k, v] : slope[j]) sum += double(row[k] * v);
                a[i * n + j] = a[j * n + i] = sum;
            }
        }
        bool more = false;
        for (int tries = 0; tries < 6; tries++, hold *= 4) {
            Numbers m = a, d = b;
            for (size_t i = 0; i < n; i++) m[i * n + i] += hold * (a[i * n + i] + 1e-4);
            if (!solved(std::move(m), d, n)) continue;
            std::vector<Layer> all = layers;
            std::vector<Cover> c;
            Numbers to = moved;
            for (size_t i = 0; i < n; i++) {
                const double by = std::clamp(d[i], -6.0, 6.0);
                double& v = numbers[i].of(all[numbers[i].layer]);
                v += by * numbers[i].step, to[i] += by;
                if (numbers[i].color) v = std::clamp(v, 0.0, 255.0);
            }
            for (const Layer& l : all) c.push_back(cover(l.form, s.w, s.h));
            std::vector<float> next = off(all, c, to);
            const double e = cost(next);
            if (!(e < now)) continue;
            more = now - e > 1e-3 * now;
            layers = std::move(all), covers = std::move(c), moved = std::move(to), r = std::move(next), now = e, hold = std::max(hold / 4, 1e-4);
            break;
        }
        if (!more) break;
    }
}

// Sides that lean by less than the texels can show are upright or level.
void set_upright(const Source& s, std::vector<Layer>& layers) {
    std::optional<Match> before;
    for (Layer& l : layers) {
        if (l.form.kind != Kind::Polygon && l.form.kind != Kind::Line) continue;
        Numbers& p = l.form.p;
        const size_t n = l.form.kind == Kind::Line ? 2 : p.size() / 2;
        for (size_t u = 0; u < n; u++)
            for (size_t axis = 0; axis < 2; axis++) {
                const size_t v = (u + 1) % n;
                const double d = std::abs(p[2 * u + axis] - p[2 * v + axis]), e = std::abs(p[2 * u + 1 - axis] - p[2 * v + 1 - axis]);
                if (d <= 0 || d >= 1.7 || e <= 5 * d) continue;
                if (!before) before = match(s, layers);
                const Numbers old = p;
                const double m = (p[2 * u + axis] + p[2 * v + axis]) / 2;
                bool good = false;
                for (const double t : {std::nearbyint(m), std::nearbyint(m * 2) / 2, m}) {
                    p = old;
                    p[2 * u + axis] = p[2 * v + axis] = t;
                    const Match now = match(s, layers);
                    if ((good = now.off <= before->off + 0.25 && now.bad <= before->bad)) {
                        before = now;
                        break;
                    }
                }
                if (!good) p = old;
            }
    }
}

// Lines that go on beyond the picture do not end round at its edge.
void run_out(const Source& s, std::vector<Layer>& layers) {
    for (Layer& l : layers) {
        Numbers& p = l.form.p;
        const Numbers old = p;
        const auto beyond = [&](double x, double y, double dx, double dy, double r) {
            return (x < r + 1 && dx < -0.3) || (x > s.w - r - 1 && dx > 0.3) || (y < r + 1 && dy < -0.3) || (y > s.h - r - 1 && dy > 0.3);
        };
        const Kind k = l.form.kind;
        if (k == Kind::Line || k == Kind::Angle || k == Kind::Cross) {
            std::vector<std::pair<size_t, size_t>> ends{{0, 2}, {k == Kind::Angle ? 4 : 2, k == Kind::Angle ? 2 : 0}};
            if (k == Kind::Cross) ends.push_back({4, 6}), ends.push_back({6, 4});
            for (const auto& [e, o] : ends) {
                const double dx = old[e] - old[o], dy = old[e + 1] - old[o + 1], far = std::max(std::hypot(dx, dy), 1e-6);
                if (beyond(old[e], old[e + 1], dx / far, dy / far, std::abs(old.back()))) p[e] += 4 * dx / far, p[e + 1] += 4 * dy / far;
            }
        } else if (k == Kind::Arc && old[2] * old[4] >= 0.5 && old[4] < 1.6) {
            double low = old[3] - old[4], high = old[3] + old[4];
            const double more = (old[5] + 3) / old[2];
            for (const int side : {-1, 1}) {
                const double t = side < 0 ? old[3] - old[4] : old[3] + old[4];
                if (beyond(old[0] + old[2] * std::cos(t), old[1] + old[2] * std::sin(t), -side * std::sin(t), side * std::cos(t), old[5])) (side < 0 ? low : high) += side * more;
            }
            p[3] = (low + high) / 2, p[4] = (high - low) / 2;
        }
        if (p == old) continue;
        const Numbers longer = std::exchange(p, old);
        const Match before = match(s, layers);
        p = longer;
        if (const Match now = match(s, layers); now.off > before.off + 0.5 || now.bad > before.bad) p = old;
    }
}

}  // namespace

std::vector<Point> edge_of(const Mask& m) {
    std::vector<Point> best;
    double most = -1;
    Mask seen(m.w, m.h);
    constexpr int kX[] = {1, 1, 0, -1, -1, -1, 0, 1}, kY[] = {0, 1, 1, 1, 0, -1, -1, -1};
    const auto on = [&](int x, int y) { return x >= 0 && y >= 0 && x < m.w && y < m.h && m.at(x, y); };
    for (int y = 0; y < m.h; y++)
        for (int x = 0; x < m.w; x++) {
            if (!m.at(x, y) || seen.at(x, y)) continue;
            std::vector<std::pair<int, int>> todo{{x, y}};
            seen.at(x, y) = 1;
            while (!todo.empty()) {
                const auto [a, b] = todo.back();
                todo.pop_back();
                for (int k = 0; k < 8; k++)
                    if (on(a + kX[k], b + kY[k]) && !seen.at(a + kX[k], b + kY[k])) seen.at(a + kX[k], b + kY[k]) = 1, todo.push_back({a + kX[k], b + kY[k]});
            }
            // x, y is the first texel of its first line: nothing is to the left of it or above
            std::vector<Point> line;
            int a = x, b = y, from = 5, first = -1;
            for (size_t steps_left = 4 * m.on.size(); steps_left; steps_left--) {
                int way = -1;
                for (int k = 0; k < 8 && way < 0; k++)
                    if (on(a + kX[(from + k) % 8], b + kY[(from + k) % 8])) way = (from + k) % 8;
                if (way < 0 || (a == x && b == y && way == first)) break;
                if (first < 0) first = way;
                line.push_back({double(a), double(b)});
                a += kX[way], b += kY[way], from = (way + 5 + (way % 2 == 0)) % 8;
            }
            if (line.empty()) line.push_back({double(x), double(y)});
            if (const double size = area(line); size > most) most = size, best = std::move(line);
        }
    return best;
}

std::vector<Point> corners(const std::vector<Point>& line, double most, bool closed) {
    const size_t n = line.size();
    if (n < 3) return line;
    std::vector<Point> out;
    const std::function<void(size_t, size_t)> split = [&](size_t from, size_t to) {  // to: may be beyond the end
        const Point &p = line[from % n], &q = line[to % n];
        const double length = std::max(std::hypot(q[0] - p[0], q[1] - p[1]), 1e-9);
        size_t at = 0;
        double far = most;
        for (size_t i = from + 1; i < to; i++)
            if (const double d = std::abs(turn(p, q, line[i % n])) / length; d > far) far = d, at = i;
        if (at) split(from, at), split(at, to);
        else out.push_back(p);
    };
    if (closed) {
        const auto farthest = [&](size_t from) {
            return size_t(std::ranges::max_element(line, {}, [&](const Point& p) { return std::hypot(p[0] - line[from][0], p[1] - line[from][1]); }) - line.begin());
        };
        size_t a = farthest(farthest(farthest(0))), b = farthest(a);
        if (a == b) return {line[a]};
        if (a > b) std::swap(a, b);
        split(a, b), split(b, a + n);
    } else split(0, n - 1), out.push_back(line.back());
    for (size_t i = !closed; i + !closed < out.size() && out.size() > 3;) {  // what is nearly straight
        const Point &p = out[(i + out.size() - 1) % out.size()], &q = out[(i + 1) % out.size()];
        const double dx = q[0] - p[0], dy = q[1] - p[1], d = turn(p, q, out[i]);
        if (d * d <= 0.5 * most * most * (dx * dx + dy * dy) && dx != 0 && dy != 0) out.erase(out.begin() + std::ptrdiff_t(i));
        else i++;
    }
    return out;
}

Filled fill(const std::vector<Rgba>& c, const std::vector<Point>& at, bool straight) {
    const size_t count = c.size();
    std::vector<double> x, y;
    for (const Point& p : at) x.push_back(p[0]), y.push_back(p[1]);
    Rgba middle, mean{};
    for (size_t k = 0; k < 4; k++) {
        std::vector<double> v;
        for (const Rgba& t : c) v.push_back(t[k]), mean[k] += t[k] / double(count);
        middle[k] = median(std::move(v));
    }
    const auto off = [&](auto&& color) {
        double sum = 0;
        for (size_t i = 0; i < count; i++) {
            const Rgba e = color(i);
            double most = 0;
            for (size_t k = 0; k < 4; k++) most = std::max(most, (c[i][k] - e[k]) * (c[i][k] - e[k]));
            sum += most;
        }
        return std::sqrt(sum / double(count));
    };
    const double flat = off([&](size_t) { return middle; });
    Rgba rounded = middle;
    for (double& v : rounded) v = std::nearbyint(v);
    Filled best{{'f', {}, {}, {rounded}}, flat};
    double least = flat;
    if (count < 10 || flat <= 3.5) return best;
    // colours at some places of `along`, as they fit best
    const auto run = [&](const std::vector<double>& along, double from, double to, size_t n, double cost, char how, const std::array<double, 4>& where) {
        const auto place = [&](double v) {
            const double step = std::clamp((v - from) / std::max(to - from, 1e-9), 0.0, 1.0) * double(n - 1);
            const size_t i = std::min(size_t(step), n - 2);
            return std::pair{i, step - double(i)};
        };
        Numbers a(n * n), b(n * 4);
        for (size_t i = 0; i < n; i++) {
            a[i * n + i] = 1e-4;
            for (size_t k = 0; k < 4; k++) b[i * 4 + k] = 1e-4 * middle[k];
        }
        for (size_t t = 0; t < count; t++) {
            const auto [i, part] = place(along[t]);
            const double w[2] = {1 - part, part};
            for (size_t u = 0; u < 2; u++) {
                for (size_t v = 0; v < 2; v++) a[(i + u) * n + i + v] += w[u] * w[v];
                for (size_t k = 0; k < 4; k++) b[(i + u) * 4 + k] += w[u] * c[t][k];
            }
        }
        if (!solved(std::move(a), b, n, 4)) return;
        for (double& v : b) v = std::clamp(v, 0.0, 255.0);
        const double r = off([&](size_t t) {
            const auto [i, part] = place(along[t]);
            Rgba e;
            for (size_t k = 0; k < 4; k++) e[k] = b[i * 4 + k] * (1 - part) + b[(i + 1) * 4 + k] * part;
            return e;
        });
        if (r + cost + 0.35 * double(n) >= least) return;
        least = r + cost + 0.35 * double(n);
        best = {{how, where, {}, {}}, r};
        for (size_t i = 0; i < n; i++) best.filling.at.push_back(from + (to - from) * double(i) / double(n - 1)), best.filling.colors.push_back({b[i * 4], b[i * 4 + 1], b[i * 4 + 2], b[i * 4 + 3]});
    };
    double mx = 0, my = 0, xx = 1e-9, xy = 0, yy = 1e-9;
    for (size_t i = 0; i < count; i++) mx += x[i] / double(count), my += y[i] / double(count);
    Rgba by_x{}, by_y{}, spread{};
    for (size_t i = 0; i < count; i++) {
        const double dx = x[i] - mx, dy = y[i] - my;
        xx += dx * dx, xy += dx * dy, yy += dy * dy;
        for (size_t k = 0; k < 4; k++) by_x[k] += dx * c[i][k], by_y[k] += dy * c[i][k], spread[k] += (c[i][k] - mean[k]) * (c[i][k] - mean[k]);
    }
    const double det = xx * yy - xy * xy;
    double steepest = -1, angle = 0;
    for (size_t k = 0; k < 4 && det > 1e-6; k++) {
        const double gx = (by_x[k] * yy - by_y[k] * xy) / det, gy = (by_y[k] * xx - by_x[k] * xy) / det;
        if (const double v = std::hypot(gx, gy) * std::sqrt(spread[k] / double(count)); v > steepest) steepest = v, angle = std::atan2(gy, gx);
    }
    std::vector<double> along(count);
    for (const double a : {0.0, kPi / 2, angle}) {
        for (size_t i = 0; i < count; i++) along[i] = x[i] * std::cos(a) + y[i] * std::sin(a);
        const auto [low, high] = std::ranges::minmax(along);
        for (const size_t n : {2, 3, 5, 8, 12}) {
            if (high - low < double(n)) break;
            run(along, low, high, n, a == 0 || a == kPi / 2 ? 1.0 : 1.8, 'l', {a});
        }
    }
    const auto [x0, x1] = std::ranges::minmax(x);
    const auto [y0, y1] = std::ranges::minmax(y);
    const double a = std::max((x1 - x0) / 2, 1.0), b = std::max((y1 - y0) / 2, 1.0);
    if (std::min(a, b) <= 3 || (straight && flat < 40)) return best;
    for (const Point& q : {Point{mx, my}, Point{(x0 + x1) / 2, (y0 + y1) / 2}}) {
        for (size_t i = 0; i < count; i++) along[i] = std::hypot((x[i] - q[0]) / a, (y[i] - q[1]) / b);
        for (const size_t n : {2, 3, 5, 8}) run(along, 0, std::ranges::max(along), n, 2.0, 'r', {q[0], q[1], a, b});
    }
    return best;
}

bool solved(std::vector<double> a, std::vector<double>& b, size_t n, size_t sides) {
    for (size_t i = 0; i < n; i++) {
        for (size_t j = 0; j <= i; j++) {
            double v = a[i * n + j];
            for (size_t k = 0; k < j; k++) v -= a[i * n + k] * a[j * n + k];
            if (i != j) a[i * n + j] = v / a[j * n + j];
            else if (v > 1e-14) a[i * n + i] = std::sqrt(v);
            else return false;
        }
    }
    for (size_t s = 0; s < sides; s++) {
        for (size_t i = 0; i < n; i++) {
            for (size_t k = 0; k < i; k++) b[i * sides + s] -= a[i * n + k] * b[k * sides + s];
            b[i * sides + s] /= a[i * n + i];
        }
        for (size_t i = n; i-- > 0;) {
            for (size_t k = i + 1; k < n; k++) b[i * sides + s] -= a[k * n + i] * b[k * sides + s];
            b[i * sides + s] /= a[i * n + i];
        }
    }
    return true;
}

std::vector<Layer> find_shapes(const Drawing& d, const Look& look, const Stop& stop) {
    constexpr int kMostAreas = 40;
    Source s{d.w, d.h, {}, {}, stop};
    for (const uint32_t t : d.texels) {
        const float a = float(t >> 24);
        s.texels.push_back({float(t & 255) * a / 255, float(t >> 8 & 255) * a / 255, float(t >> 16 & 255) * a / 255, a});
        s.straight.push_back({double(t & 255), double(t >> 8 & 255), double(t >> 16 & 255), double(a)});
    }
    struct Best {
        double cost;
        std::vector<Layer> layers;
    };
    std::optional<Best> best;
    std::set<std::pair<std::vector<int>, size_t>> seen;
    for (const int apart_by : look.apart ? std::vector{look.apart} : std::vector{12, 20, 30, 44})
        for (const int thick : look.apart ? std::vector{look.thick} : std::vector{2, 3}) {
            const Areas all = areas(s, apart_by, thick);
            if (all.count > kMostAreas || !seen.insert({all.of, size_t(std::ranges::count_if(all.mixed, [](const Mixed& m) { return m.a >= 0; }))}).second) continue;
            // what can lie at the bottom: the areas at the picture's edge, those of one colour together
            struct Ground {
                int length;
                std::vector<int> areas;
                Texel color;
            };
            std::vector<Ground> grounds;
            for (int k = 0; k < all.count; k++) {
                int length = 0;
                std::array<std::vector<double>, 4> colors;
                for (int i = 0; i < int(all.of.size()); i++) {
                    if (all.of[size_t(i)] != k) continue;
                    const int x = i % s.w, y = i / s.w;
                    length += x == 0 || y == 0 || x == s.w - 1 || y == s.h - 1;
                    for (size_t v = 0; v < 4; v++) colors[v].push_back(s.texels[size_t(i)][v]);
                }
                if (!length) continue;
                Texel c;
                for (size_t v = 0; v < 4; v++) c[v] = float(median(std::move(colors[v])));
                const auto same = std::ranges::find_if(grounds, [&](const Ground& g) { return apart(g.color, c) < 12; });
                if (same != grounds.end()) same->length += length, same->areas.push_back(k);
                else grounds.push_back({length, {k}, c});
            }
            const bool has_clear = std::ranges::any_of(grounds, [](const Ground& g) { return g.color[3] < 20; });
            std::ranges::stable_sort(grounds, std::greater{}, &Ground::length);
            std::vector<Ground> tried;
            for (size_t i = 0; i < grounds.size(); i++)
                if (i < 2 || grounds[i].color[3] < 20) tried.push_back(grounds[i]);
            for (size_t i = 0; i < tried.size(); i++) {
                if (look.apart && int(i) != look.ground) continue;
                std::optional<Built> b = build(s, all, tried[i].areas);
                if (!b || b->layers.empty()) continue;
                if (b->layers.size() > 1 && b->cost > 400 && best && b->cost > 2 * best->cost) continue;
                std::vector<Cover> covers;
                for (const Layer& l : b->layers) covers.push_back(cover(l.form, s.w, s.h));
                Match now = match(s, lay(b->layers, covers, s.w, s.h));
                for (size_t l = b->layers.size(); l-- > 0;) {  // without those that change nothing
                    if (b->layers.size() < 2 || b->layers.size() > 25) break;
                    const auto at = std::ptrdiff_t(l);
                    std::vector<Layer> fewer = b->layers;
                    std::vector<Cover> their = covers;
                    fewer.erase(fewer.begin() + at), their.erase(their.begin() + at);
                    const Match m = match(s, lay(fewer, their, s.w, s.h));
                    if (m.bad > now.bad || m.off >= now.off + 1) continue;
                    b->cost -= b->costs[l] * 0.9;
                    b->layers = std::move(fewer), covers = std::move(their), now = m;
                    b->costs.erase(b->costs.begin() + at), b->off.erase(b->off.begin() + at);
                }
                double cost = b->cost + (tried[i].color[3] < 20 || !has_clear ? 0 : 3) + now.bad * 1.5 + now.off + 0.002 * now.mean * s.w * s.h;
                for (const double off : b->off) cost += 0.6 * std::max(0.0, off - 6);
                if (!best || cost < best->cost) best = Best{cost, std::move(b->layers)};
            }
        }
    if (!best) return {};
    if (look.hold > 0) refine(s, best->layers, look.hold);
    set_upright(s, best->layers);
    run_out(s, best->layers);
    return std::move(best->layers);
}

}  // namespace redraw
