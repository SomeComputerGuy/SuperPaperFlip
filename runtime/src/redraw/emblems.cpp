#include "emblems.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <random>

namespace redraw {
namespace {

// Where the hats have their emblem, in whole texels: enough to look for it there. All else is measured in the player's picture.
struct Place {
    uint64_t texture;
    int w, h;  // of the drawing
    char letter;  // N: an M from the side, of which only one half shows
    bool mirrored;
    int turn;  // about so many degrees
    int x, y;  // about the middle of the emblem
};
constexpr Place kPlaces[] = {
#include "emblems.inc"
};

using Numbers = std::vector<double>;
struct Point {
    double x = 0, y = 0;
};
using Corners = std::vector<Point>;

// plain letters, 1 high and 1 wide
const Corners kM{{.29, .02}, {.51, .43}, {.75, .06}, {1, .93}, {.79, 1}, {.68, .6}, {.5, .88}, {.32, .56}, {.18, 1}, {0, .83}};
const Corners kN{{.8, 0}, {1, .97}, {.6, 1}, {.57, .5}, {0, .85}, {0, .45}};
const Corners kL{{.05, 0}, {.45, 0}, {.45, .68}, {1, .66}, {1, 1}, {.1, 1}};

// Least squares by Levenberg and Marquardt; what is farther off than `scale` counts less.
template <typename Errors>
Numbers least(const Errors& errors, Numbers p, double scale, double step, int rounds = 25) {
    const size_t n = p.size();
    auto cost = [&](const Numbers& r) {
        double all = 0;
        for (const double e : r) all += std::sqrt(1 + e * e / (scale * scale)) - 1;
        return all;
    };
    Numbers r = errors(p);
    double now = cost(r), damp = 1e-3;
    for (int round = 0; round < rounds && damp < 1e6; round++) {
        std::vector<Numbers> slopes(n);
        for (size_t k = 0; k < n; k++) {
            Numbers q = p;
            q[k] += step;
            slopes[k] = errors(q);
            for (size_t i = 0; i < r.size(); i++) slopes[k][i] = (slopes[k][i] - r[i]) / step;
        }
        std::vector<Numbers> a(n, Numbers(n + 1));
        for (size_t i = 0; i < r.size(); i++) {
            const double weight = 1 / std::sqrt(1 + r[i] * r[i] / (scale * scale));
            for (size_t k = 0; k < n; k++) {
                if (slopes[k][i] == 0) continue;
                for (size_t l = k; l < n; l++) a[k][l] += weight * slopes[k][i] * slopes[l][i];
                a[k][n] -= weight * slopes[k][i] * r[i];
            }
        }
        for (size_t k = 0; k < n; k++)
            for (size_t l = 0; l < k; l++) a[k][l] = a[l][k];
        for (bool better = false; !better && damp < 1e6;) {
            std::vector<Numbers> m = a;
            for (size_t k = 0; k < n; k++) m[k][k] += damp * a[k][k] + 1e-9;
            for (size_t k = 0; k < n; k++) {
                const size_t best = size_t(std::ranges::max_element(m.begin() + long(k), m.end(), {}, [&](const Numbers& row) { return std::abs(row[k]); }) - m.begin());
                std::swap(m[k], m[best]);
                for (size_t i = 0; i < n; i++) {
                    if (i == k) continue;
                    const double by = m[i][k] / m[k][k];
                    for (size_t l = k; by != 0 && l <= n; l++) m[i][l] -= by * m[k][l];
                }
            }
            Numbers q = p;
            for (size_t k = 0; k < n; k++) q[k] += m[k][n] / m[k][k];
            Numbers next = errors(q);
            const double then = cost(next);
            better = then < now;
            if (!better) {
                damp *= 5;
                continue;
            }
            const bool done = now - then < 1e-5 * now;
            p = std::move(q), r = std::move(next), now = then, damp /= 5;
            if (done) return p;
        }
    }
    return p;
}

// how far a place lies inside of a polygon
double inside(const Corners& c, double x, double y) {
    double far = 1e9;
    bool in = false;
    for (size_t i = 0; i < c.size(); i++) {
        const Point a = c[i], b = c[(i + 1) % c.size()], e{b.x - a.x, b.y - a.y};
        const double t = std::clamp(((x - a.x) * e.x + (y - a.y) * e.y) / (e.x * e.x + e.y * e.y + 1e-9), 0.0, 1.0);
        far = std::min(far, std::hypot(x - a.x - t * e.x, y - a.y - t * e.y));
        if ((a.y > y) != (b.y > y) && x < e.x * (y - a.y) / e.y + a.x) in = !in;
    }
    return in ? far : -far;
}

struct Oval {
    double x, y, a, b, turn;
    double inside(double u, double v) const {
        const double dx = u - x, dy = v - y, c = std::cos(turn), s = std::sin(turn), p = (dx * c + dy * s) / a, q = (dy * c - dx * s) / b, l = std::hypot(p, q) + 1e-9;
        return (1 - l) * l / std::max(std::hypot(p / a, q / b), 1e-9);
    }
};

// A bent line across the emblem, which goes on only on one side of it: the brim, or the edge of the hat.
struct Cut {
    Point at, along;
    double c0, c1, c2, side;
    double inside(double x, double y) const {
        const double u = (x - at.x) * along.x + (y - at.y) * along.y, v = (y - at.y) * along.x - (x - at.x) * along.y;
        return (c0 + c1 * u + c2 * u * u - v) * side;
    }
};

// The line along the brim, as far as it can be seen: a polynomial, straight on behind its ends.
struct Brim {
    Cut cut;
    Numbers bend;
    double middle, half, from, to, first, last, wide;
    double raw(double u) const {
        double all = 0;
        for (const double b : bend) all = all * ((u - middle) / half) + b;
        return all;
    }
    double at(double u) const {
        const double c = std::clamp(u, first, last), slope = u < first ? (raw(first + .5) - raw(first)) * 2 : (raw(last) - raw(last - .5)) * 2;
        return raw(c) + (u - c) * slope;
    }
    double along(double x, double y) const { return (x - cut.at.x) * cut.along.x + (y - cut.at.y) * cut.along.y; }
    // below 0: above the line
    double below(double x, double y) const {
        const double u = std::clamp(along(x, y), from, to), v = (y - cut.at.y) * cut.along.x - (x - cut.at.x) * cut.along.y, slope = (at(u + .1) - at(u - .1)) / .2;
        return (v - at(u)) / std::sqrt(1 + slope * slope);
    }
};

const Place* place_of(uint64_t texture, const Drawing& d) {
    const auto p = std::ranges::find(kPlaces, texture, &Place::texture);
    return p != std::end(kPlaces) && p->w == d.w && p->h == d.h ? p : nullptr;
}

Corners hull(Corners p) {
    std::ranges::sort(p, [](Point a, Point b) { return a.x != b.x ? a.x < b.x : a.y < b.y; });
    Corners out;
    for (int way = 0; way < 2; way++) {
        const size_t begin = out.size();
        for (const Point& q : p) {
            while (out.size() >= begin + 2) {
                const Point a = out[out.size() - 2], b = out.back();
                if ((b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x) > 0) break;
                out.pop_back();
            }
            out.push_back(q);
        }
        out.pop_back();
        std::ranges::reverse(p);
    }
    return out;
}

float most(const Color& c) { return std::max({c[0], c[1], c[2]}); }
float shade(const Color& c) { return most(c) - std::min({c[0], c[1], c[2]}); }

}  // namespace

struct Emblem {
    int x0, y0, w, h;  // the part of the drawing where it is
    std::vector<Color> colors;
    std::vector<uint8_t> drawn;
    Color ink, line{};  // of the letter, and of the line along the brim
    Corners letter;
    Oval oval;
    std::vector<Cut> cuts;  // but for the brim's
    std::optional<Brim> brim;

    size_t place(int x, int y) const { return size_t(y) * w + x; }
    const Color& color(int x, int y) const { return colors[place(std::clamp(x, 0, w - 1), std::clamp(y, 0, h - 1))]; }
    template <typename Value>
    double between(double x, double y, const Value& value) const {
        const int a = int(std::floor(x -= .5)), b = int(std::floor(y -= .5));
        const double r = x - a, s = y - b;
        return (value(a, b) * (1 - r) + value(a + 1, b) * r) * (1 - s) + (value(a, b + 1) * (1 - r) + value(a + 1, b + 1) * r) * s;
    }
    bool find(const Place& p, const Drawing& d);
    void find_letter(const Place& p, const std::vector<uint8_t>& ink_there);
    bool find_oval(const std::vector<uint8_t>& white, const std::vector<uint8_t>& ink_there);
    void find_brim(const Cut& cut);
    double shown(double x, double y) const {  // above 0: the emblem is there
        double in = oval.inside(x, y);
        for (const Cut& c : cuts) in = std::min(in, c.inside(x, y));
        return brim ? std::min(in, -brim->below(x, y)) : in;
    }
};

bool Emblem::find(const Place& p, const Drawing& d) {
    constexpr int kAround = 28;
    x0 = std::max(p.x - kAround, 0), y0 = std::max(p.y - kAround, 0);
    w = std::min(p.x + kAround, d.w) - x0, h = std::min(p.y + kAround, d.h) - y0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint32_t t = d.texels[size_t(y + y0) * d.w + x + x0];
            colors.push_back({float(t & 255), float(t >> 8 & 255), float(t >> 16 & 255)});
            drawn.push_back(uint8_t(t >> 31));
        }
    // the white part that lies nearest to the middle, and what is coloured like the letter within it
    std::vector<uint8_t> white(colors.size());
    double best = 0;
    std::vector<uint8_t> seen(colors.size());
    for (size_t start = 0; start < colors.size(); start++) {
        auto is_white = [&](size_t i) { return drawn[i] && std::ranges::min(colors[i]) > 235; };
        if (seen[start] || !is_white(start)) continue;
        std::vector<size_t> part{start};
        seen[start] = 1;
        double near = 0;
        for (size_t n = 0; n < part.size(); n++) {
            const int x = int(part[n]) % w, y = int(part[n]) / w;
            near += std::hypot(x + x0 - p.x, y + y0 - p.y) < 14;
            for (int v = std::max(y - 1, 0); v <= std::min(y + 1, h - 1); v++)
                for (int u = std::max(x - 1, 0); u <= std::min(x + 1, w - 1); u++)
                    if (const size_t i = place(u, v); !seen[i] && is_white(i)) seen[i] = 1, part.push_back(i);
        }
        if (near <= best) continue;
        best = near;
        std::ranges::fill(white, 0);
        for (const size_t i : part) white[i] = 1;
    }
    if (best < 30) return false;
    Corners all;
    for (size_t i = 0; i < white.size(); i++)
        if (white[i]) all.push_back({double(int(i) % w), double(int(i) / w)});
    const Corners around = hull(all);
    if (around.size() < 3) return false;
    const size_t main = p.letter == 'L' ? 1 : 0;  // red or green
    std::vector<uint8_t> letter_there(colors.size());
    std::array<std::vector<float>, 3> inks;
    for (size_t i = 0; i < colors.size(); i++) {
        const Color& c = colors[i];
        if (!drawn[i] || white[i] || c[main] != most(c) || shade(c) < 85 || c[main] < 130 || inside(around, int(i) % w, int(i) / w) < 0) continue;
        for (size_t k = 0; k < 3; k++) inks[k].push_back(c[k]);
        letter_there[i] = 1;
    }
    if (inks[0].size() < 13) return false;
    for (size_t k = 0; k < 3; k++) {
        std::ranges::nth_element(inks[k], inks[k].begin() + long(inks[k].size() / 2));
        ink[k] = inks[k][inks[k].size() / 2];
    }
    for (size_t i = 0; i < colors.size(); i++) letter_there[i] &= difference(colors[i], ink) < 60;
    find_letter(p, letter_there);
    return find_oval(white, letter_there);
}

void Emblem::find_letter(const Place& p, const std::vector<uint8_t>& there) {
    const Color axis{ink[0] - 255, ink[1] - 255, ink[2] - 255};
    const float length = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
    struct Texel {
        double x, y, part;
    };
    std::vector<Texel> texels;
    double l = 1e9, r = -1e9, t = 1e9, b = -1e9;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (there[place(x, y)]) l = std::min(l, double(x)), r = std::max(r, x + 1.0), t = std::min(t, double(y)), b = std::max(b, y + 1.0);
            bool near = false;
            for (int v = std::max(y - 3, 0); v <= std::min(y + 3, h - 1) && !near; v++)
                for (int u = std::max(x - 3, 0); u <= std::min(x + 3, w - 1) && !near; u++) near = std::abs(u - x) + std::abs(v - y) <= 3 && there[place(u, v)];
            const Color& c = color(x, y);
            const float part = ((c[0] - 255) * axis[0] + (c[1] - 255) * axis[1] + (c[2] - 255) * axis[2]) / length;
            float off = 0;
            for (size_t k = 0; k < 3; k++) off += std::pow(c[k] - 255 - part * axis[k], 2.0f);
            if (near && drawn[place(x, y)] && std::sqrt(off) < 26) texels.push_back({double(x), double(y), std::clamp(part, 0.0f, 1.0f)});
        }
    auto errors = [&](const Corners& c) {
        Numbers out;
        for (const Texel& q : texels) {
            double part = 0;
            for (int k = 0; k < 16; k++) part += std::clamp(inside(c, q.x + (k % 4 + .5) / 4, q.y + (k / 4 + .5) / 4) + .5, 0.0, 1.0) / 16;
            out.push_back(part - q.part);
        }
        return out;
    };
    Corners plain = p.letter == 'M' ? kM : p.letter == 'N' ? kN : kL;
    if (p.mirrored) for (Point& c : plain) c.x = 1 - c.x;
    if (p.turn) {
        const double cosine = std::cos(p.turn * std::numbers::pi / 180), sine = std::sin(p.turn * std::numbers::pi / 180);
        for (Point& c : plain) c = {c.x * cosine - c.y * sine, c.x * sine + c.y * cosine};
        const auto [x0, x1] = std::ranges::minmax(plain, {}, &Point::x);
        const auto [y0, y1] = std::ranges::minmax(plain, {}, &Point::y);
        for (Point& c : plain) c = {(c.x - x0.x) / (x1.x - x0.x), (c.y - y0.y) / (y1.y - y0.y)};
    }
    auto laid = [&](const Numbers& a) {
        Corners out;
        for (const Point& c : plain) out.push_back({c.x * a[0] + c.y * a[1] + a[4], c.x * a[2] + c.y * a[3] + a[5]});
        return out;
    };
    const Corners first = laid(least([&](const Numbers& a) { return errors(laid(a)); }, {r - l, 0, 0, b - t, l, t}, .1, .02));
    auto corners = [](const Numbers& a) {
        Corners out;
        for (size_t i = 0; i < a.size(); i += 2) out.push_back({a[i], a[i + 1]});
        return out;
    };
    Numbers start;
    for (const Point& c : first) start.push_back(c.x), start.push_back(c.y);
    letter = corners(least([&](const Numbers& a) {
        Numbers out = errors(corners(a));
        for (size_t i = 0; i < a.size(); i++) out.push_back(.15 * (a[i] - start[i]));
        return out;
    }, start, .1, .02));
}

bool Emblem::find_oval(const std::vector<uint8_t>& white, const std::vector<uint8_t>& there) {
    // how blue the hat is beside it: the colour that tells it best from white
    std::vector<float> beside;
    double mx = 0, my = 0, count = 0;
    double least_x = 1e9, most_x = 0, least_y = 1e9, most_y = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const size_t i = place(x, y);
            if (white[i] || there[i]) {
                mx += x + .5, my += y + .5, count++;
                least_x = std::min(least_x, double(x)), most_x = std::max(most_x, x + 1.0), least_y = std::min(least_y, double(y)), most_y = std::max(most_y, y + 1.0);
                continue;
            }
            if (!drawn[i] || most(colors[i]) < 130 || shade(colors[i]) < 85) continue;
            bool near = false;
            for (int v = std::max(y - 3, 0); v <= std::min(y + 3, h - 1); v++)
                for (int u = std::max(x - 3, 0); u <= std::min(x + 3, w - 1); u++) near |= std::abs(u - x) + std::abs(v - y) <= 3 && white[place(u, v)];
            if (near) beside.push_back(colors[i][2]);
        }
    mx /= count, my /= count;
    float blue = 0;
    if (!beside.empty()) std::ranges::nth_element(beside, beside.begin() + long(beside.size() / 2)), blue = beside[beside.size() / 2];
    std::vector<double> on(colors.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const size_t i = place(x, y);
            const Color& c = colors[i];
            if (!drawn[i] || (shade(c) < 45 && most(c) < 215)) continue;  // grey: mixed with a dark line, which is on top
            on[i] = std::clamp((c[2] - blue) / (255 - blue), 0.0f, 1.0f);
            if (difference(c, ink) < 90) on[i] = std::max(on[i], std::clamp(inside(letter, x + .5, y + .5) + 1.3, 0.0, 1.0));
            if (white[i] || there[i]) on[i] = 1;
        }
    // from the middle outwards: where it ends
    Corners ends;
    for (int k = 0; k < 180; k++) {
        const double c = std::cos(k * std::numbers::pi / 90), s = std::sin(k * std::numbers::pi / 90);
        double end = -1;
        for (double z = 0; z < 30; z += .1) {
            const double x = mx + z * c, y = my + z * s;
            const bool out = between(x, y, [&](int a, int b) { return a >= 0 && b >= 0 && a < w && b < h ? on[place(a, b)] : 0.0; }) < .5;
            if (!out) end = -1;
            else if (end < 0) end = z;
            else if (z - end >= 2) break;
        }
        if (end >= 0) ends.push_back({mx + end * c, my + end * s});
    }
    if (ends.size() < 40) return false;
    // most ends lie on the oval, none outside
    const double wide = std::max(most_x - least_x, most_y - least_y) / 2;
    auto score = [&](const Oval& o) {
        double all = 0;
        for (const Point& e : ends) {
            const double far = o.inside(e.x, e.y);
            all += (std::abs(far) < .45) - 3 * (far < -.9);
        }
        const double large = std::max(o.a, o.b), small = std::min(o.a, o.b);
        return all - 6 * (large - small) / large - (large > 1.35 * wide ? 8 : 0) - (small < .35 * wide ? 200 : 0);
    };
    std::mt19937 dice(1);
    double best = -1e9;
    for (int n = 0; n < 3000; n++) {
        std::array<std::array<double, 6>, 5> m;
        for (auto& row : m) {
            const Point e = ends[dice() % ends.size()];
            const double x = e.x - mx, y = e.y - my;
            row = {x * x, x * y, y * y, x, y, 1};
        }
        bool solved = true;
        for (size_t k = 0; k < 5 && solved; k++) {
            std::ranges::swap(m[k], *std::ranges::max_element(m.begin() + long(k), m.end(), {}, [&](const auto& row) { return std::abs(row[k]); }));
            solved = std::abs(m[k][k]) > 1e-6;
            for (size_t i = 0; i < 5 && solved; i++)
                if (i != k)
                    for (size_t l = 5; l + 1 > k; l--) m[i][l] -= m[i][k] / m[k][k] * m[k][l];
        }
        if (!solved) continue;
        std::array<double, 5> c;
        for (size_t k = 0; k < 5; k++) c[k] = m[k][5] / m[k][k];
        const double det = 4 * c[0] * c[2] - c[1] * c[1];
        if (det <= 0) continue;
        const double x = (c[1] * c[4] - 2 * c[2] * c[3]) / det, y = (c[1] * c[3] - 2 * c[0] * c[4]) / det, k = 1 + c[0] * x * x + c[1] * x * y + c[2] * y * y;
        const double mean = (c[0] + c[2]) / 2 / k, off = std::hypot(c[0] - c[2], c[1]) / 2 / k;
        if (mean - std::abs(off) <= 0) continue;
        const Oval o{x + mx, y + my, 1 / std::sqrt(mean + off), 1 / std::sqrt(mean - off), std::atan2(c[1], c[0] - c[2]) / 2};
        if (const double s = score(o); s > best) best = s, oval = o;
    }
    if (best < 30) return false;
    for (int n = 0; n < 4; n++) {
        Corners near;
        for (const Point& e : ends)
            if (std::abs(oval.inside(e.x, e.y)) < .8) near.push_back(e);
        const Numbers o = least([&](const Numbers& q) {
            Numbers out{.3 * (q[2] - q[3])};
            for (const Point& e : near) out.push_back(Oval{q[0], q[1], q[2], q[3], q[4]}.inside(e.x, e.y));
            return out;
        }, {oval.x, oval.y, oval.a, oval.b, oval.turn}, .2, 1e-3);
        oval = {o[0], o[1], o[2], o[3], o[4]};
    }
    // where it ends before that, something lies on it
    struct Fit {
        Cut cut;
        double off;
    };
    auto curve = [&](const Corners& q) {
        double x = 0, y = 0, xx = 0, xy = 0, yy = 0;
        for (const Point& e : q) x += e.x / double(q.size()), y += e.y / double(q.size());
        for (const Point& e : q) xx += (e.x - x) * (e.x - x), xy += (e.x - x) * (e.y - y), yy += (e.y - y) * (e.y - y);
        const double turn = std::atan2(2 * xy, xx - yy) / 2;
        Cut c{{x, y}, {std::cos(turn), std::sin(turn)}, 0, 0, 0, 1};
        if (c.along.x < 0) c.along = {-c.along.x, -c.along.y};
        c.side = (my - y) * c.along.x - (mx - x) * c.along.y > 0 ? -1 : 1;
        auto with = [&](const Numbers& n) { return Cut{c.at, c.along, n[0], n[1], std::clamp(n[2], -.04, .04), 1}; };
        const Numbers n = least([&](const Numbers& a) {
            Numbers out{a[2] * 3};
            for (const Point& e : q) out.push_back(with(a).inside(e.x, e.y));
            return out;
        }, {0, 0, 0}, .3, 1e-3);
        const double side = c.side;
        c = with(n);
        double off = 0;
        for (const Point& e : q) off += std::min(std::abs(c.inside(e.x, e.y)), 1.5);
        c.side = side;
        return Fit{c, off};
    };
    std::vector<Corners> runs;
    size_t start = 0;  // at an end that lies on the oval
    while (start < ends.size() && oval.inside(ends[start].x, ends[start].y) > 1) start++;
    int gap = 99;
    for (size_t k = 0; k < ends.size(); k++) {
        const Point e = ends[(start + k) % ends.size()];
        if (oval.inside(e.x, e.y) <= 1) {
            gap++;
            continue;
        }
        if (gap > 5) runs.emplace_back();
        gap = 0;
        runs.back().push_back(e);
    }
    std::vector<Cut> found;
    for (const Corners& q : runs) {
        if (q.size() < 5) continue;
        const Fit one = curve(q);
        double two = 1e9;
        std::array<Cut, 2> parts{};
        for (size_t k = 6; k + 6 < q.size(); k++) {
            const Fit a = curve(Corners(q.begin(), q.begin() + long(k))), b = curve(Corners(q.begin() + long(k), q.end()));
            if (a.off + b.off < two) two = a.off + b.off, parts = {a.cut, b.cut};
        }
        const double corner = std::abs(parts[0].along.x * parts[1].along.y - parts[0].along.y * parts[1].along.x);
        if (one.off > .25 * double(q.size()) && two < .5 * one.off && corner > .5) found.insert(found.end(), parts.begin(), parts.end());
        else found.push_back(one.cut);
    }
    for (const Cut& c : found)
        if (!brim && std::abs(c.along.x) > .8 && c.side > 0) find_brim(c);
        else cuts.push_back(c);
    // the line's colour is that of the dark texels which are not as good as black
    std::array<std::vector<float>, 3> dark;
    for (size_t i = 0; i < colors.size(); i++)
        if (drawn[i] && most(colors[i]) < 90 && most(colors[i]) > 24)
            for (size_t k = 0; k < 3; k++) dark[k].push_back(colors[i][k]);
    for (size_t k = 0; k < 3 && !dark[k].empty(); k++) {
        std::ranges::nth_element(dark[k], dark[k].begin() + long(dark[k].size() / 2));
        line[k] = dark[k][dark[k].size() / 2];
    }
    return true;
}

void Emblem::find_brim(const Cut& cut) {
    auto bend = [&](double u) { return cut.c0 + cut.c1 * u + cut.c2 * u * u; };
    auto spot = [&](double u, double v) { return Point{cut.at.x + u * cut.along.x - v * cut.along.y, cut.at.y + u * cut.along.y + v * cut.along.x}; };
    // how dark, against the hat's own colour
    std::vector<double> dark(colors.size());
    const bool red = ink[0] > ink[1];
    for (size_t i = 0; i < dark.size(); i++)
        if (drawn[i]) dark[i] = red ? std::clamp((205 - most(colors[i])) / 125, 0.0f, 1.0f) : std::clamp((125 - most(colors[i])) / 85, 0.0f, 1.0f);
    auto darkness = [&](Point p) { return between(p.x, p.y, [&](int a, int b) { return dark[place(std::clamp(a, 0, w - 1), std::clamp(b, 0, h - 1))]; }); };
    double from = 1e9, to = -1e9;
    for (double u = -40; u <= 40; u += .5) {
        const Point p = spot(u, bend(u));
        bool on = oval.inside(p.x, p.y) > 0;
        for (const Cut& c : cuts) on &= c.inside(p.x, p.y) > 0;
        if (on) from = std::min(from, u), to = std::max(to, u);
    }
    if (from > to) return;
    // from both ends of what it cuts off, along the dark line
    struct Seen {
        double u, v;
    };
    std::vector<Seen> seen;
    std::vector<double> widths;
    for (const double step : {.5, -.5}) {
        const double begin = step > 0 ? to : from;
        double slope = (bend(begin) - bend(begin - step * 2)) / 2 , v = bend(begin) + .8 + slope * 3 / 2;
        slope /= 2;
        int lost = 0;
        for (double u = begin + step * 3; u >= -40 && u <= 40; u += step) {
            const Point p = spot(u, v);
            if (p.x <= 1 || p.y <= 1 || p.x >= w - 1 || p.y >= h - 1) break;
            double sum = 0, at = 0, full = 0;
            for (double z = -3.5; z < 3.55; z += .1) {
                const double d = darkness(spot(u, v + z)), near = d * std::exp(-z * z / 4.84);
                full += d * .1, sum += near, at += near * z;
            }
            if (full > 3.6) break;  // the outline of the hat
            if (sum * .1 < .35) {
                if (++lost > 4) break;
                v += slope;
                continue;
            }
            lost = 0;
            const double m = v + at / sum;
            seen.push_back({u, m});
            widths.push_back(full);
            slope = .8 * slope + .2 * std::clamp(m - v + slope, -.8, .8);
            v = std::abs(m - v) < 1.5 ? m + slope : v + slope;
        }
    }
    Brim b{cut, {}, 0, 1, from, to, from, to, 1.5};
    if (!widths.empty()) {
        std::ranges::nth_element(widths, widths.begin() + long(widths.size() / 2));
        b.wide = std::clamp(widths[widths.size() / 2], 1.3, 2.0);
    }
    const size_t followed = seen.size();
    for (const Seen& s : seen) b.first = std::min(b.first, s.u), b.last = std::max(b.last, s.u);
    for (double u = from; u <= to; u += .5) seen.push_back({u, bend(u) + b.wide / 2});
    b.first -= 1, b.last += 1;
    b.middle = (b.first + b.last) / 2, b.half = (b.last - b.first) / 2;
    b.bend = least([&](const Numbers& q) {
        Brim t = b;
        t.bend = q;
        Numbers out;
        for (const Seen& s : seen) out.push_back(t.raw(s.u) - s.v);
        return out;
    }, Numbers(followed > 16 ? 4 : 3), .4, 1e-3);
    // on to the outline, if that is near
    b.from = b.first, b.to = b.last;
    for (const double step : {-.25, .25}) {
        double& end = step < 0 ? b.from : b.to;
        for (int k = 1; k < 33; k++) {
            const double u = (step < 0 ? b.first : b.last) + step * k;
            const Point p = spot(u, b.at(u));
            double solid = 0;
            for (int y = -1; y <= 1; y++)
                for (int x = -1; x <= 1; x++) solid += most(color(int(p.x) + x, int(p.y) + y)) < 95;
            if (p.x < 0 || p.y < 0 || p.x >= w || p.y >= h || solid > 7) {
                end = u + step * 3;
                break;
            }
        }
    }
    brim = std::move(b);
}

std::shared_ptr<const Emblem> emblem_of(uint64_t texture, const Drawing& d) {
    const Place* p = place_of(texture, d);
    auto e = std::make_shared<Emblem>();
    return p && e->find(*p, d) ? e : nullptr;
}

void take_off(const Emblem& e, Drawing& d) {
    // what the texels become: the hat's colour above or below the brim, or that of its line; and which texels tell those colours
    enum What : uint8_t { Stays, Above, Below, Line };
    std::vector<uint8_t> what(e.colors.size()), tells(e.colors.size());
    auto near_dark = [&](int x, int y, float level) {
        double all = 0, dark = 0;
        for (int v = -2; v <= 2; v++)
            for (int u = -2; u <= 2; u++) {
                const double weight = std::exp(-(u * u + v * v) / 2.0);
                all += weight, dark += weight * (most(e.color(x + u, y + v)) < level);
            }
        return dark / all;
    };
    // a glove behind the hat's dark line is as grey as the emblem's rim, but is not reached from there
    std::vector<uint8_t> beside_it(e.colors.size());
    std::vector<size_t> reached;
    const auto reach = [&](int x, int y) {
        const size_t i = e.place(x, y);
        if (beside_it[i] || !e.drawn[i] || most(e.colors[i]) <= 72) return;
        beside_it[i] = 1;
        reached.push_back(i);
    };
    for (int y = 0; y < e.h; y++)
        for (int x = 0; x < e.w; x++)
            if (e.oval.inside(x + .5, y + .5) > 0) reach(x, y);
    for (size_t n = 0; n < reached.size(); n++) {
        const int x = int(reached[n]) % e.w, y = int(reached[n]) / e.w;
        if (x) reach(x - 1, y);
        if (x + 1 < e.w) reach(x + 1, y);
        if (y) reach(x, y - 1);
        if (y + 1 < e.h) reach(x, y + 1);
    }
    for (int y = 0; y < e.h; y++)
        for (int x = 0; x < e.w; x++) {
            const size_t i = e.place(x, y);
            if (!e.drawn[i]) continue;
            const double u = x + .5, v = y + .5, in = e.oval.inside(u, v), below = e.brim ? e.brim->below(u, v) : -99;
            const bool on_line = e.brim && std::abs(below) < e.brim->wide / 2 + 1.4 && e.brim->along(u, v) > e.brim->from && e.brim->along(u, v) < e.brim->to;
            double cut = 99;
            for (const Cut& c : e.cuts) cut = std::min(cut, c.inside(u, v));
            const Color& c = e.colors[i];
            const What side = below < 0 ? Above : Below;
            const bool pure = shade(c) > 85 && most(c) > 110;
            const bool mixed = shade(c) < (e.ink[0] > e.ink[1] ? 100 : 62) || (e.ink[0] > e.ink[1] && c[2] > 50);
            if (in > -1.6 && cut > -.6 && below < 3) what[i] = side;
            else if (on_line) what[i] = most(c) < 90 && below < .5 && near_dark(x, y, 90) > .66 ? Line : side;
            else if (cut < .3 && cut > -5 && in > -7 && below < .3 && (in > -1 || difference(c, e.ink) < 85 || near_dark(x, y, 95) > .3)) what[i] = Line;
            else if (mixed && most(c) > 72 && (beside_it[i] || below > 0) && (in > -6 || std::abs(below) < 5)) what[i] = near_dark(x, y, 72) > .62 ? Line : side;
            else if (in > -3.6 && below < 0 && most(c) > 120 && near_dark(x, y, 95) < .3) what[i] = Above;
            else if (pure && std::abs(in) < 26 && near_dark(x, y, 95) < .12) tells[i] = in < -2.2 && below < -1.2 ? Above : below > .5 ? Below : Stays;
        }
    for (size_t i = 0; i < what.size(); i++) {
        if (what[i] == Stays) continue;
        Color color = e.line;
        if (what[i] != Line) {
            float all = 0;
            Color sum{};
            for (size_t s = 0; s < tells.size(); s++) {
                if (tells[s] != what[i]) continue;
                const float a = float(int(s) % e.w - int(i) % e.w), b = float(int(s) / e.w - int(i) / e.w), far = a * a + b * b, weight = 1 / (far * far * far);
                for (int c = 0; c < 3; c++) sum[c] += e.colors[s][c] * weight;
                all += weight;
            }
            if (all) for (int c = 0; c < 3; c++) color[c] = sum[c] / all;
        }
        uint32_t& to = d.texels[(i / e.w + e.y0) * d.w + i % e.w + e.x0];
        to = 0xFF000000;
        for (int c = 0; c < 3; c++) to |= uint32_t(color[c] + 0.5f) << 8 * c;
    }
}

void put_on(const Emblem& e, const Drawing& d, std::vector<Color>& large) {
    constexpr int kFiner = 4;
    Corners letter = e.letter;
    if (e.brim)  // it stands on the line, but does not quite touch it
        for (Point& c : letter)
            if (const double over = e.brim->below(c.x, c.y) + e.brim->wide / 2; over > -.55 && over < 1.1) c.x += e.brim->cut.along.y * (over + .55), c.y -= e.brim->cut.along.x * (over + .55);
    for (int y = 0; y < e.h * kTimes; y++)
        for (int x = 0; x < e.w * kTimes; x++) {
            float white = 0, ink = 0, line = 0;
            for (int k = 0; k < kFiner * kFiner; k++) {
                const double u = (x + (k % kFiner + .5) / kFiner) / kTimes, v = (y + (k / kFiner + .5) / kFiner) / kTimes;
                if (e.shown(u, v) > 0) (inside(letter, u, v) > 0 ? ink : white)++;
                if (!e.brim) continue;
                const double along = e.brim->along(u, v), past = std::max({e.brim->from - along, along - e.brim->to, 0.0});
                line += std::hypot(e.brim->below(u, v), past) < e.brim->wide / 2;
            }
            if (!white && !ink && !line) continue;
            Color& to = large[size_t(y + e.y0 * kTimes) * d.w * kTimes + x + e.x0 * kTimes];
            constexpr float kAll = kFiner * kFiner;
            for (int c = 0; c < 3; c++) {
                to[c] = (to[c] * (kAll - white - ink) + 255 * white + e.ink[c] * ink) / kAll;
                to[c] += (e.line[c] - to[c]) * line / kAll;
            }
        }
}

}  // namespace redraw
