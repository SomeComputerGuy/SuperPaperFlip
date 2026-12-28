#include "painted.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace redraw {

// `layers`, from the lowest on, each a shape and what fills it, all in texels of the original:
// P round n x y ...: a polygon, `round` larger on all sides with round corners; E x y a b angle: an oval;
// S half n x0 y0 x1 y1 ...: lines with round ends, `half` of their width.
// f colour; l angle n at colour ...: a run of colours along that angle; r x y a b n at colour ...: from a middle outwards, as an oval;
// -: a hole. '=' before it: its opacity takes the place of what lies below. A colour is red, green, blue, opacity in hex.
struct Painting {
    uint64_t texture;
    int w, h;
    const char* layers;
};

namespace {

constexpr Painting kPaintings[] = {
#include "painted.inc"
};
static_assert(std::ranges::is_sorted(kPaintings, {}, &Painting::texture));

// The Pure Hearts among the small icons: one heart, a little too wide for the 40 texels of its picture, which cut it straight on
// both sides. Only its outline; the inside is enlarged like any drawing.
constexpr int kHeartSize = 40;
struct Heart {
    uint64_t texture;
    float x, y;
};
constexpr Heart kHearts[] = {
    {0x14B3D2A447032756, 19.55f, 19.65f},
    {0x40990C3687EEF028, 20.37f, 19.71f},
    {0x4CFCFB09CD475DA5, 20.43f, 20.16f},
    {0x930ED6D60FA07F2E, 19.99f, 19.90f},
    {0x9430E92A66E81D45, 19.85f, 19.57f},
    {0xB1025542890105CA, 19.86f, 19.73f},
    {0xD86B5EED298431DD, 20.13f, 20.46f},
    {0xF3576C39E8E45C69, 20.40f, 19.71f},
};
constexpr char kHeart[] =
    "P 0 72 "
    "0 -12.9 0.7 -13.66 1.39 -14.35 2.09 -14.97 2.79 -15.52 3.5 -15.99 4.21 -16.4 4.94 -16.74 5.68 -17.01 6.43 -17.23 7.2 -17.37 7.99 -17.46 "
    "8.8 -17.49 10.5 -17.36 12.05 -16.98 13.46 -16.37 14.73 -15.55 15.86 -14.54 16.83 -13.37 17.66 -12.05 18.35 -10.6 18.88 -9.05 19.26 -7.41 19.49 -5.71 "
    "19.57 -3.96 19.33 -1.25 18.64 1.3 17.56 3.69 16.15 5.9 14.47 7.95 12.58 9.84 10.53 11.57 8.38 13.13 6.2 14.54 4.04 15.79 1.95 16.88 "
    "0 17.82 -1.95 16.88 -4.04 15.79 -6.2 14.54 -8.38 13.13 -10.53 11.57 -12.58 9.84 -14.47 7.95 -16.15 5.9 -17.56 3.69 -18.64 1.3 -19.33 -1.25 "
    "-19.57 -3.96 -19.49 -5.71 -19.26 -7.41 -18.88 -9.05 -18.35 -10.6 -17.66 -12.05 -16.83 -13.37 -15.86 -14.54 -14.73 -15.55 -13.46 -16.37 -12.05 -16.98 -10.5 -17.36 "
    "-8.8 -17.49 -7.99 -17.46 -7.2 -17.37 -6.43 -17.23 -5.68 -17.01 -4.94 -16.74 -4.21 -16.4 -3.5 -15.99 -2.79 -15.52 -2.09 -14.97 -1.39 -14.35 -0.7 -13.66 ";

// What the original has as a glare, a thick bar with a dot, and the one that is drawn instead: a crescent along the edge and a drop.
constexpr char kOldGlare[] = "S 2.7 1 13.6 -9.6 13.6 -4.5 S 3.1 1 13.4 -4.5 11.6 1.2 S 3.7 1 8.8 4.6 9.6 3.6";
constexpr char kGlare[] =
    "P 0.2 32 13.1 -10.24 13.51 -9.5 13.86 -8.71 14.16 -7.88 14.4 -7.02 14.58 -6.12 14.7 -5.21 14.77 -4.27 14.76 -3.1 14.59 "
    "-1.65 14.25 -0.27 13.75 1.05 13.11 2.31 12.35 3.5 11.49 4.63 10.53 5.69 9.5 6.69 9.98 5.16 10.52 3.81 10.99 2.53 11.38 "
    "1.3 11.69 0.12 11.91 -1.02 12.07 -2.14 12.16 -3.26 12.2 -4.19 12.26 -4.98 12.34 -5.76 12.45 -6.56 12.56 -7.39 12.69 "
    "-8.25 12.82 -9.16 l 1.5708 2 -11 ffffffff 4 ffffffbf "
    "E 6.35 7.95 1.3 0.95 2.53 f fffffff2";

using Rgba = std::array<float, 4>;  // 0 to 1

struct Reader {
    const char* at;

    char letter() {
        while (*at == ' ') at++;
        return *at ? *at++ : 0;
    }
    float number() {
        const bool below = letter() == '-';
        if (!below) at--;
        double v = 0, part = 1;
        for (; *at >= '0' && *at <= '9'; at++) v = v * 10 + (*at - '0');
        if (*at == '.')
            for (at++; *at >= '0' && *at <= '9'; at++) v += (part /= 10) * (*at - '0');
        return float(below ? -v : v);
    }
    Rgba color() {
        while (*at == ' ') at++;
        Rgba c{};
        for (float& v : c) {
            auto digit = [&] { const char d = *at++; return d <= '9' ? d - '0' : d - 'a' + 10; };
            const int high = digit();
            v = float(high * 16 + digit()) / 255;
        }
        return c;
    }
};

struct Shape {
    char kind;
    float size = 0;  // of the round corners, or half the width of lines
    std::array<float, 5> oval{};
    float across = 1, along = 0;              // the oval's cosine and sine
    std::vector<std::array<float, 4>> lines;  // of a polygon: its sides
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;

    explicit Shape(Reader& in) : kind(in.letter()) {
        if (kind == 'E') {
            for (float& v : oval) v = in.number();
            across = std::cos(oval[4]), along = std::sin(oval[4]);
            const float r = std::max(oval[2], oval[3]);
            left = oval[0] - r, right = oval[0] + r, top = oval[1] - r, bottom = oval[1] + r;
            return;
        }
        size = in.number();
        lines.resize(size_t(in.number()));
        for (auto& l : lines)
            for (size_t i = 0; i < (kind == 'P' ? 2 : 4); i++) l[i] = in.number();
        for (size_t i = 0; i < lines.size() && kind == 'P'; i++) {
            const auto& next = lines[(i + 1) % lines.size()];
            lines[i][2] = next[0], lines[i][3] = next[1];
        }
        for (const auto& l : lines) {
            left = std::min({left, l[0] - size, l[2] - size}), right = std::max({right, l[0] + size, l[2] + size});
            top = std::min({top, l[1] - size, l[3] - size}), bottom = std::max({bottom, l[1] + size, l[3] + size});
        }
    }

    // how far a point is outside of it, less than 0 inside
    float outside(float x, float y) const {
        if (kind == 'E') {
            const float a = oval[2], b = oval[3];
            x -= oval[0], y -= oval[1];
            if (a == b) return std::hypot(x, y) - a;
            const float u = x * across + y * along, v = y * across - x * along;
            const float far = std::hypot(u / a, v / b), steep = std::hypot(u / (a * a), v / (b * b));
            return steep < 1e-9f ? -std::min(a, b) : far * (far - 1) / steep;
        }
        float least = 1e18f;
        bool in = false;
        for (const auto& [x0, y0, x1, y1] : lines) {
            const float ex = x1 - x0, ey = y1 - y0, dx = x - x0, dy = y - y0;
            const float t = std::clamp((dx * ex + dy * ey) / (ex * ex + ey * ey + 1e-12f), 0.0f, 1.0f);
            least = std::min(least, (dx - ex * t) * (dx - ex * t) + (dy - ey * t) * (dy - ey * t));
            if (kind == 'P' && (y0 <= y) != (y1 <= y) && x < x0 + dy * ex / ey) in = !in;
        }
        least = std::sqrt(least);
        return (in ? -least : least) - size;
    }
};

struct Fill {
    bool instead;
    char kind;
    std::array<float, 4> from{};  // of 'l' the cosine and sine
    std::vector<std::pair<float, Rgba>> run;

    explicit Fill(Reader& in) : instead(false), kind(in.letter()) {
        if (kind == '=') instead = true, kind = in.letter();
        if (kind == 'f') run.push_back({0.0f, in.color()});
        if (kind != 'l' && kind != 'r') return;
        for (int i = 0; i < (kind == 'l' ? 1 : 4); i++) from[size_t(i)] = in.number();
        run.resize(size_t(in.number()));
        for (auto& [at, color] : run) at = in.number(), color = in.color();
        if (kind == 'l') from = {std::cos(from[0]), std::sin(from[0])};
    }

    Rgba color(float x, float y) const {
        if (run.size() == 1) return run[0].second;
        const float at = kind == 'l' ? x * from[0] + y * from[1] : std::hypot((x - from[0]) / from[2], (y - from[1]) / from[3]);
        size_t n = 1;
        while (n + 1 < run.size() && run[n].first < at) n++;
        const auto& [a, low] = run[n - 1];
        const auto& [b, high] = run[n];
        const float t = std::clamp((at - a) / std::max(b - a, 1e-6f), 0.0f, 1.0f);
        Rgba c;
        for (size_t k = 0; k < 4; k++) c[k] = low[k] + (high[k] - low[k]) * t;
        return c;
    }
};

}  // namespace

const Painting* painting_of(uint64_t texture, int w, int h) {
    const auto p = std::ranges::lower_bound(kPaintings, texture, {}, &Painting::texture);
    return p != std::end(kPaintings) && p->texture == texture && p->w == w && p->h == h ? p : nullptr;
}

std::vector<uint8_t> heart_outline(uint64_t texture, int w, int h) {
    const auto heart = std::ranges::find(kHearts, texture, &Heart::texture);
    if (heart == std::end(kHearts) || w != kHeartSize || h != kHeartSize) return {};
    Reader in{kHeart};
    const Shape shape(in);
    std::vector<uint8_t> out;
    for (int y = 0; y < h * kTimes; y++)
        for (int x = 0; x < w * kTimes; x++) {
            const float far = shape.outside((float(x) + 0.5f) / kTimes - heart->x, (float(y) + 0.5f) / kTimes - heart->y) * kTimes;
            out.push_back(uint8_t(std::clamp(0.5f - far, 0.0f, 1.0f) * 255 + 0.5f));
        }
    return out;
}

void cardboard(uint64_t texture, int w, int h, std::vector<Color>& large) {
    // measured in the originals: a wave between two sheets of paper
    struct Edge {
        uint64_t texture;
        int w, h, left, right, top;
        float length, crest, middle;
        Color paper, dark;
    };
    constexpr float kHeight = 1.41f, kThick = 0.9f;
    constexpr int kHigh = 3;
    constexpr Edge kEdges[] = {
        {0xA12EEC40894A28DA, 360, 184, 15, 337, 147, 8.2454f, 6.788f, 148.27f, {146, 122, 86}, {104, 75, 28}},
        {0xAC44373CA564ED3D, 360, 184, 15, 337, 147, 8.2454f, 6.788f, 148.27f, {146, 122, 86}, {104, 75, 28}},   // Japanese
        {0x7AA7A81C222CCFBA, 368, 192, 22, 347, 152, 8.3374f, 5.026f, 153.54f, {200, 178, 125}, {142, 108, 30}},  // Korean
    };
    const auto e = std::ranges::find(kEdges, texture, &Edge::texture);
    if (e == std::end(kEdges) || w != e->w || h != e->h) return;
    const float whole = 2 * std::numbers::pi_v<float> / e->length;
    for (int y = e->top * kTimes; y < (e->top + kHigh) * kTimes; y++)
        for (int x = e->left * kTimes; x < e->right * kTimes; x++) {
            const float u = (float(x) + 0.5f) / kTimes, v = (float(y) + 0.5f) / kTimes, turn = whole * (u - e->crest);
            const float slope = whole * kHeight * std::sin(turn);
            const float far = std::abs(v - e->middle - kHeight * std::cos(turn)) / std::sqrt(1 + slope * slope);
            const float paper = std::clamp((kThick / 2 - far) * kTimes + 0.5f, 0.0f, 1.0f);
            Color& to = large[size_t(y) * size_t(w) * kTimes + size_t(x)];
            for (size_t k = 0; k < 3; k++) to[k] = e->dark[k] + (e->paper[k] - e->dark[k]) * paper;
        }
}

void heart_glare(uint64_t texture, int w, int h, std::vector<Color>& large) {
    const auto heart = std::ranges::find(kHearts, texture, &Heart::texture);
    if (heart == std::end(kHearts) || w != kHeartSize || h != kHeartSize) return;
    std::vector<Shape> before;
    for (Reader in{kOldGlare}; *in.at;) before.emplace_back(in);
    std::vector<std::pair<Shape, Fill>> glare;
    for (Reader in{kGlare}; *in.at;) {
        const Shape shape(in);
        glare.emplace_back(shape, Fill(in));
    }
    const std::vector<Color> had = large;
    const int across = w * kTimes;
    for (int y = 0; y < h * kTimes; y++)
        for (int x = 0; x < across; x++) {
            const float u = (float(x) + 0.5f) / kTimes - heart->x, v = (float(y) + 0.5f) / kTimes - heart->y;
            Color& to = large[size_t(y) * across + x];
            auto lay = [&](const Color& c, float part) {
                for (size_t k = 0; k < 3; k++) to[k] += (c[k] - to[k]) * part;
            };
            float far = 1e9f;
            for (const Shape& s : before) far = std::min(far, s.outside(u, v));
            // both halves of a heart are the same
            const int other = std::clamp(int(std::lround((2 * heart->x) * kTimes)) - 1 - x, 0, across - 1);
            if (far < 0.25f) lay(had[size_t(y) * across + other], std::clamp(0.5f - far * 2, 0.0f, 1.0f));
            for (const auto& [shape, fill] : glare)
                if (const float out = shape.outside(u, v) * kTimes; out < 0.5f) {
                    const Rgba c = fill.color(u, v);
                    lay({c[0] * 255, c[1] * 255, c[2] * 255}, std::min(0.5f - out, 1.0f) * c[3]);
                }
        }
}

std::vector<uint32_t> paint(int w, int h, const char* layers) { return paint({0, w, h, layers}); }

std::vector<uint32_t> paint(const Painting& p) {
    const int w = p.w * kTimes, h = p.h * kTimes;
    std::vector<Rgba> all(size_t(w) * h);  // the colours times the opacity
    for (Reader in{p.layers}; *in.at;) {
        const Shape shape(in);
        const Fill fill(in);
        const int x0 = std::max(int(shape.left * kTimes) - 2, 0), x1 = std::min(int(shape.right * kTimes) + 3, w);
        const int y0 = std::max(int(shape.top * kTimes) - 2, 0), y1 = std::min(int(shape.bottom * kTimes) + 3, h);
        const Rgba flat = fill.kind == 'f' ? fill.run[0].second : Rgba{};
        auto lay = [&](int x, int y, float part) {
            Rgba& to = all[size_t(y) * w + x];
            const Rgba c = fill.run.size() > 1 ? fill.color((float(x) + 0.5f) / kTimes, (float(y) + 0.5f) / kTimes) : flat;
            const float over = part * c[3], left = 1 - (fill.instead || fill.kind == '-' ? part : over);
            for (size_t k = 0; k < 4; k++) to[k] = to[k] * left + (k < 3 ? c[k] * over : over);
        };
        // a square whose middle is far enough from the edge is all inside or all outside
        constexpr int kSquare = 8;
        constexpr float kFar = (kSquare * std::numbers::sqrt2_v<float> / 2 + 1) / kTimes;
        for (int top = y0; top < y1; top += kSquare)
            for (int left = x0; left < x1; left += kSquare) {
                const int right = std::min(left + kSquare, x1), bottom = std::min(top + kSquare, y1);
                const float middle = shape.kind == 'E' ? 0 : shape.outside((float(left) + kSquare / 2) / kTimes, (float(top) + kSquare / 2) / kTimes);
                if (middle > kFar) continue;
                for (int y = top; y < bottom; y++)
                    for (int x = left; x < right; x++) {
                        const float part = middle < -kFar ? 1 : std::clamp(0.5f - shape.outside((float(x) + 0.5f) / kTimes, (float(y) + 0.5f) / kTimes) * kTimes, 0.0f, 1.0f);
                        if (part > 0) lay(x, y, part);
                    }
            }
    }
    std::vector<uint32_t> out(all.size());
    std::vector<uint8_t> known(all.size());
    std::vector<int> empty;
    for (size_t i = 0; i < all.size(); i++) {
        const float a = all[i][3];
        known[i] = a > 1e-3f;
        if (!known[i]) {
            empty.push_back(int(i));
            continue;
        }
        out[i] = uint32_t(a * 255 + 0.5f) << 24;
        for (size_t k = 0; k < 3; k++) out[i] |= uint32_t(std::clamp(all[i][k] / a, 0.0f, 1.0f) * 255 + 0.5f) << 8 * k;
    }
    // First what is beside it in the picture. Then the other side: that is next to an edge where the picture repeats, and maps let some repeat
    // whose file says they do not.
    for (const bool around : {false, true})
        for (int round = 0; round < 2 * kTimes && !empty.empty(); round++) {
            std::vector<int> now;
            std::erase_if(empty, [&](int i) {
                const int x = i % w, y = i / w;
                for (auto [u, v] : {std::pair{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}}) {
                    if (around) u = (u + w) % w, v = (v + h) % h;
                    if (u < 0 || u >= w || v < 0 || v >= h || !known[size_t(v) * w + u]) continue;
                    out[size_t(i)] = out[size_t(v) * w + u] & 0xFFFFFF;
                    now.push_back(i);
                    return true;
                }
                return false;
            });
            for (const int i : now) known[size_t(i)] = 1;
        }
    return out;
}

}  // namespace redraw
