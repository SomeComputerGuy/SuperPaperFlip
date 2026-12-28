#include "buttons.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <numbers>
#include <string_view>

#include "painted.h"
#include "pixels.h"

namespace redraw::buttons {
namespace {

enum class Does { Two, One, Flip };

// Seen from the front: a disc. Seen from above: `face` is the lower edge of its upper side, below it one sees the side. All in texels.
struct Picture {
    uint64_t texture;
    int w, h;
    Does does;
    float x, half;             // middle, half the width
    float top, face, bottom;   // face 0: a disc
    float ring;                // width of the dark edge
    bool bubble = false;
    float around = 0;  // half the width of a black disc behind it
};
constexpr Picture kPictures[] = {
    {0x42BCA1C8AB4B3DFB, 48, 48, Does::Flip, 24.5f, 20.2f, 4.3f, 0, 44.7f, 3.0f},
    {0xC4A6D5884F8E8519, 40, 40, Does::One, 19.5f, 17.2f, 2.8f, 0, 37.2f, 2.9f},
    {0x341C9FD2189ACC61, 40, 40, Does::Two, 19.5f, 17.2f, 2.3f, 0, 36.7f, 2.9f},
    {0x9385DA9C84917672, 40, 40, Does::One, 20.2f, 18.0f, 2.0f, 28.4f, 37.0f, 2.7f},
    {0x7CDC488C8AAC0FFE, 40, 40, Does::One, 20.0f, 17.8f, 6.2f, 32.7f, 37.0f, 2.7f},
    {0x6B099107B1C20A06, 40, 40, Does::Two, 20.2f, 18.0f, 2.3f, 29.4f, 37.7f, 2.7f},
    {0x4CD31DF78A31C8D4, 40, 40, Does::Two, 20.0f, 17.8f, 7.1f, 33.7f, 38.0f, 2.7f},
    {0xFF3270A64A8B87B2, 56, 56, Does::Flip, 28.5f, 23.2f, 5.0f, 39.2f, 50.0f, 3.6f},
    {0x4986DA0FFF2E544E, 56, 56, Does::Flip, 28.0f, 23.0f, 10.5f, 45.2f, 50.0f, 3.6f},
    {0x38DCF921A993679A, 56, 72, Does::Two, 28.2f, 18.9f, 10.0f, 38.2f, 46.8f, 2.6f, true},
    {0x169F2321518EAFA5, 48, 48, Does::Two, 23.5f, 18.4f, 5.1f, 32.2f, 41.8f, 2.9f, false, 20.5f},  // "Press 2" on the title
};

std::mutex g_mutex;
Marks g_marks;
std::atomic<uint32_t> g_version = 0;

using Line = std::array<float, 4>;
using Lines = std::vector<Line>;

void bow(Lines& to, float x, float y, float a, float b, float from, float turn) {  // angles in quarter turns, clockwise from the right
    constexpr int kSteps = 12;
    const auto at = [&](int i) { const float t = (from + turn * float(i) / kSteps) * std::numbers::pi_v<float> / 2; return std::pair{x + a * std::cos(t), y + b * std::sin(t)}; };
    for (int i = 0; i < kSteps; i++) {
        const auto [x0, y0] = at(i);
        const auto [x1, y1] = at(i + 1);
        to.push_back({x0, y0, x1, y1});
    }
}

constexpr float kHalf = 0.12f;            // of a line's width
constexpr float kUp = 0.5f - kHalf;       // so that a letter is 1 high

// The middle of the lines of one letter around 0, and half its width; none: there is no such letter.
float letter(char c, Lines& to) {
    const auto lines = [&](std::initializer_list<Line> l) { to.insert(to.end(), l); };
    switch (c) {
    case 'A': return lines({{-0.33f, kUp, 0, -kUp}, {0.33f, kUp, 0, -kUp}, {-0.22f, 0.14f, 0.22f, 0.14f}}), 0.33f;
    case 'B':
        lines({{-0.25f, -kUp, -0.25f, kUp}, {-0.25f, -kUp, 0.03f, -kUp}, {-0.25f, -0.02f, 0.05f, -0.02f}, {-0.25f, kUp, 0.05f, kUp}});
        bow(to, 0.03f, (-kUp - 0.02f) / 2, 0.19f, (kUp - 0.02f) / 2, -1, 2);
        return bow(to, 0.05f, (kUp - 0.02f) / 2, 0.21f, (kUp + 0.02f) / 2, -1, 2), 0.26f;
    case 'X': return lines({{-0.28f, -kUp, 0.28f, kUp}, {-0.28f, kUp, 0.28f, -kUp}}), 0.28f;
    case 'Y': return lines({{-0.3f, -kUp, 0, 0.02f}, {0.3f, -kUp, 0, 0.02f}, {0, 0.02f, 0, kUp}}), 0.3f;
    case 'L': return lines({{-0.2f, -kUp, -0.2f, kUp}, {-0.2f, kUp, 0.22f, kUp}}), 0.21f;
    case 'R':
        lines({{-0.25f, -kUp, -0.25f, kUp}, {-0.25f, -kUp, 0.03f, -kUp}, {-0.25f, 0.04f, 0.03f, 0.04f}, {0.03f, 0.04f, 0.26f, kUp}});
        return bow(to, 0.03f, (0.04f - kUp) / 2, 0.21f, (0.04f + kUp) / 2, -1, 2), 0.26f;
    case 'T': return lines({{-0.28f, -kUp, 0.28f, -kUp}, {0, -kUp, 0, kUp}}), 0.28f;
    case 'Z': return lines({{-0.26f, -kUp, 0.26f, -kUp}, {0.26f, -kUp, -0.26f, kUp}, {-0.26f, kUp, 0.26f, kUp}}), 0.26f;
    case '1': return lines({{-0.13f, -0.24f, 0.05f, -kUp}, {0.05f, -kUp, 0.05f, kUp}}), 0.13f;
    case '2':
        bow(to, 0, -0.16f, 0.23f, 0.22f, 2, 2);
        return lines({{0.23f, -0.16f, 0.16f, 0.03f}, {0.16f, 0.03f, -0.24f, kUp}, {-0.24f, kUp, 0.25f, kUp}}), 0.25f;
    default: return 0;
    }
}

struct Sign {
    Lines lines;
    float width = 0;  // of one that is 1 high
    float half = kHalf;
    uint32_t color = 0x313131;  // red in the highest byte
};

Sign sign_of(std::string_view mark, Brand brand) {
    Sign s;
    const auto symbol = [&](uint32_t color) { s.width = 0.9f, s.half = 0.09f, s.color = color; };
    if (mark == "\u2715") return s.lines = {{-0.36f, -0.36f, 0.36f, 0.36f}, {-0.36f, 0.36f, 0.36f, -0.36f}}, symbol(0x4C62C4), s;
    if (mark == "\u25CB") return bow(s.lines, 0, 0, 0.4f, 0.4f, 0, 2), bow(s.lines, 0, 0, 0.4f, 0.4f, 2, 2), symbol(0xC8323C), s;
    if (mark == "\u25A1") return s.lines = {{-0.35f, -0.35f, 0.35f, -0.35f}, {0.35f, -0.35f, 0.35f, 0.35f}, {0.35f, 0.35f, -0.35f, 0.35f}, {-0.35f, 0.35f, -0.35f, -0.35f}}, symbol(0xB4508C), s;
    if (mark == "\u25B3") return s.lines = {{0, -0.42f, 0.43f, 0.32f}, {0.43f, 0.32f, -0.43f, 0.32f}, {-0.43f, 0.32f, 0, -0.42f}}, symbol(0x1E8C6E), s;
    if (mark.empty() || mark.size() > 2) return s;
    constexpr float kGap = 0.1f;
    for (const char c : mark) {
        Lines l;
        const float half = letter(c, l) + kHalf;
        if (l.empty()) return {};
        const float middle = s.width + (s.width > 0 ? kGap : 0) + half;
        for (const Line& e : l) s.lines.push_back({e[0] + middle, e[1], e[2] + middle, e[3]});
        s.width = middle + half;
    }
    for (Line& e : s.lines) e[0] -= s.width / 2, e[2] -= s.width / 2;
    if (brand == Brand::Xbox && mark.size() == 1) s.color = mark == "A" ? 0x4F8C00 : mark == "B" ? 0xC83219 : mark == "X" ? 0x1E5FBE : 0xBE8C00;
    return s;
}

struct Text {
    std::string all;
    template <class... T>
    void add(const char* format, T... values) {
        char line[160];
        std::snprintf(line, sizeof line, format, values...);
        // a library of the desktop may have set a language that writes numbers with another point, which may be several bytes long
        const std::string_view point = std::localeconv()->decimal_point;
        std::string_view rest = line;
        for (size_t at; point != "." && !point.empty() && (at = rest.find(point)) != rest.npos; rest.remove_prefix(at + point.size())) all.append(rest.substr(0, at)) += '.';
        all += rest;
    }
    void oval(float x, float y, float a, float b, uint32_t color) { add(" E %.3f %.3f %.3f %.3f 0 f %06xff", x, y, a, b, color); }
};

std::string layers(const Picture& p, const Sign& s) {
    Text t;
    if (p.bubble)
        for (const float in : {0.0f, 2.9f}) {
            const uint32_t color = in > 0 ? 0xEFEFEF : 0;
            t.oval(28, 28, 26 - in, 26 - in, color);
            t.add(" P 0 3 %.3f 48 %.3f 48 28 %.3f f %06xff", 19.0f + in * 0.9f, 37.0f - in * 0.9f, 69.5f - in * 3.2f, color);
        }
    if (p.around > 0) t.oval(p.x, (p.top + p.bottom) / 2, p.around, p.around, 0), t.oval(p.x, (p.top + p.bottom) / 2, p.half, p.half, 0x313131);
    const bool disc = p.face == 0;
    const float dark = p.bubble || !disc ? 1 : 0;
    const uint32_t edge = dark ? 0x313131 : 0x393939;
    const float high = ((disc ? p.bottom : p.face + 0.7f) - p.top) / 2, y = p.top + high;  // of the upper side
    float middle = y, across = p.half - p.ring, down = high - p.ring;
    t.oval(p.x, y, p.half, high, edge);
    if (disc) {
        t.oval(p.x, y, across, down, 0xEFEFEF);
    } else {
        const float low = p.bottom - high;
        t.oval(p.x, low, p.half, high, edge);
        t.add(" P 0 4 %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f f %06xff", p.x - p.half, y, p.x + p.half, y, p.x + p.half, low, p.x - p.half, low, edge);
        t.oval(p.x, low, across, high - p.ring, 0xADADAD);
        t.add(" P 0 4 %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f f adadadff", p.x - across, y, p.x + across, y, p.x + across, low, p.x - across, low);
        t.oval(p.x, y, p.half - 1, high, edge);
        down = high - (p.ring + 1.4f) / 2;  // its lower edge is a thinner line
        middle = p.top + p.ring + down;
        t.add(" E %.3f %.3f %.3f %.3f 0 l 1.5708 2 %.3f e6e6e6ff %.3f ffffffff", p.x, middle, across, down, middle - down, middle + down);
        const char* inner = p.does == Does::Flip || p.bubble ? "b5b5b5ff" : "dadadaff";
        t.add(" E %.3f %.3f %.3f %.3f 0 l 1.5708 2 %.3f %s %.3f e2e2e2ff", p.x, middle - 0.09f * down, across - 1.6f, down * 0.84f, middle - down, inner, middle + down * 0.7f);
        middle -= 0.09f * down;
    }
    // the sign: as large as the game's own, or as wide as the button lets it be
    const float flat = disc ? 1 : 0.8f;
    const float size = std::min({(disc ? 1.3f : 1.45f * flat) * down / flat, across * 1.55f / s.width});
    t.add(" S %.3f %d", s.half * size * (1 + flat) / 2, int(s.lines.size()));
    for (const Line& l : s.lines) t.add(" %.3f %.3f %.3f %.3f", p.x + l[0] * size, middle + l[1] * size * flat, p.x + l[2] * size, middle + l[3] * size * flat);
    t.add(" f %06xff", s.color);
    return t.all;
}

}  // namespace

void use(const Marks& marks) {
    const std::scoped_lock lock(g_mutex);
    if (marks == g_marks) return;
    g_marks = marks;
    g_version++;
}

uint32_t version() { return g_version; }

bool known(uint64_t texture, int w, int h) {
    return std::ranges::any_of(kPictures, [&](const Picture& p) { return p.texture == texture && p.w == w && p.h == h; });
}

std::vector<uint32_t> picture(uint64_t texture) {
    const auto p = std::ranges::find(kPictures, texture, &Picture::texture);
    if (p == std::end(kPictures)) return {};
    Marks marks;
    {
        const std::scoped_lock lock(g_mutex);
        marks = g_marks;
    }
    const Sign sign = sign_of(p->does == Does::Two ? marks.two : p->does == Does::One ? marks.one : marks.flip, marks.brand);
    if (sign.lines.empty()) return {};
    std::vector<uint32_t> all = paint(p->w, p->h, layers(*p, sign).c_str());
    size_t from = 0;
    for (int w = p->w * kTimes, h = p->h * kTimes; w > p->w; w /= 2, h /= 2) {
        const size_t next = all.size();
        for (int y = 0; y < h; y += 2)
            for (int x = 0; x < w; x += 2) {
                std::array<uint32_t, 4> sum{};
                uint32_t plain = 0;
                for (const auto& [u, v] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 1}}) {
                    const uint32_t c = all[from + size_t(y + v) * w + x + u], a = c >> 24;
                    for (int k = 0; k < 3; k++) sum[k] += (c >> 8 * k & 255) * a;
                    sum[3] += a, plain = c & 0xFFFFFF;
                }
                uint32_t c = (sum[3] + 2) / 4 << 24;
                for (int k = 0; k < 3; k++) c |= sum[3] ? (sum[k] + sum[3] / 2) / sum[3] << 8 * k : plain & 255u << 8 * k;
                all.push_back(c);
            }
        from = next;
    }
    return all;
}

}  // namespace redraw::buttons
