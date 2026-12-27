#include "heads.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "pixels.h"

namespace redraw {

namespace {

using Point = std::array<float, 2>;

struct Source {
    const char* file;
    uint64_t picture;
    int w, h;
    // The head's part of it, in its texels, and the colour of the line where it is cut off. Empty: the head is all there is.
    std::vector<Point> part;
    Color line;
};

// Luigi's neck
const std::vector<Point> kLuigi = {{400, 0}, {400, 186}, {122, 184}, {112, 179}, {107, 179}, {100, 183}, {92, 185}, {84, 183.5f}, {77, 180}, {70, 174.5f}, {62, 190}, {-9, 190}, {-9, 0}};

const Source kMario50 = {"a/p_wii_mario-", 0xE9C2B10D87C2C4EB, 168, 156, {}, {}};
const Source kLuigi57 = {"a/p_wii_luigi-", 0x46C21A2D5A997D5D, 180, 216, kLuigi, {49, 36, 16}};
const Source kLuigi52 = {"a/p_wii_luigi-", 0x7EC6F18A436B13F0, 180, 216, kLuigi, {49, 36, 16}};
// without the dress and the hair behind it
const Source kPeach16 = {"a/p_wii_peach-", 0x377DBB78AFE0CB78, 300, 420,
    {{400, 0}, {400, 216}, {212, 216}, {206, 220.5f}, {197, 223}, {188, 222}, {180, 221.5f}, {171, 219.5f}, {163, 217.5f}, {157, 220}, {150, 224.5f}, {141, 228.5f}, {131, 229.5f}, {122, 227.5f},
        {113, 222}, {107, 216}, {101, 218}, {94, 218}, {-9, 218}, {-9, 0}},
    {66, 52, 8}};
// without the shell and the neck
const Source kBowser9 = {"a/p_kuppa_w-", 0x9A96F2935A63B4D1, 540, 540,
    {{313, 0}, {313, 157}, {300, 164}, {293, 160.5f}, {285, 152.5f}, {274, 147}, {262, 144}, {250, 144}, {243, 146}, {250, 151}, {258, 162}, {265, 175}, {270, 188}, {271, 200}, {268, 212},
        {262, 224}, {252, 233}, {240, 239}, {231, 240}, {228, 250}, {222, 262}, {214, 271}, {212, 277}, {213, 285}, {210, 294}, {203, 301}, {193, 306}, {180, 308}, {165, 307}, {150, 304},
        {140, 320}, {-9, 320}, {-9, 0}},
    {66, 24, 33}};

constexpr int kSide = 40;  // of each icon

}  // namespace

struct Head {
    uint64_t texture;
    const Source& from;
    float scale, angle, x, y;  // how many of its texels one of the icon has, how it is turned, and what lies at the icon's 0, 0
    Color rim;
    bool shadow;
};

static const std::array<Head, 8>& heads() {
    static constexpr Color white = {231, 231, 231};
    static const std::array<Head, 8> all = {{
        // wicon.tpl 408 to 411, on a white badge with a shadow
        {0x0F4E54917BD47DD1, kMario50, 5.6721f, -0.0230f, -30.194f, -33.274f, white, true},
        {0xA486A458833B123E, kLuigi57, 5.8296f, 0.0197f, -22.452f, -10.980f, white, true},
        {0x79DC8D0A2AE9AA0D, kPeach16, 5.5f, 0, 46.5f, 49.5f, white, true},
        {0xE1433936A009A99A, kBowser9, 8.8870f, -0.1162f, 1.966f, 23.847f, white, true},
        // 378 to 381, with a thick dark line
        {0xEEA6463EEF60D231, kMario50, 5.7139f, -0.0021f, -37.358f, -33.733f, {49, 33, 16}, false},
        {0xC1122A73EDCBC8E8, kPeach16, 5.5f, 0, 40.5f, 46.5f, {66, 49, 8}, false},
        {0x1A8AD5EA1BFCF95E, kBowser9, 8.7439f, -0.1429f, -12.282f, 19.611f, {66, 24, 33}, false},
        {0x7DCD64032EAE8574, kLuigi52, 5.9119f, 0.0174f, -27.324f, -14.927f, {41, 32, 16}, false},
    }};
    return all;
}

const Head* head_of(uint64_t texture, int w, int h) {
    const auto& all = heads();
    const auto found = std::ranges::find(all, texture, &Head::texture);
    return found == all.end() || w != kSide || h != kSide ? nullptr : &*found;
}

const char* file_of(const Head& head) { return head.from.file; }
uint64_t picture_of(const Head& head) { return head.from.picture; }

// how far a place is inside of a closed line; below 0: outside
static float inside(const std::vector<Point>& line, float x, float y) {
    float nearest = std::numeric_limits<float>::max();
    bool in = false;
    for (size_t i = 0; i < line.size(); i++) {
        const auto [ax, ay] = line[i];
        const auto [bx, by] = line[(i + 1) % line.size()];
        const float u = bx - ax, v = by - ay, t = std::clamp(((x - ax) * u + (y - ay) * v) / (u * u + v * v), 0.0f, 1.0f);
        nearest = std::min(nearest, std::hypot(x - ax - t * u, y - ay - t * v));
        if ((ay > y) != (by > y) && x < ax + (y - ay) * u / v) in = !in;
    }
    return in ? nearest : -nearest;
}

std::vector<uint32_t> icon(const Head& head, const art::Picture& from) {
    const Source& source = head.from;
    if (from.w != source.w || from.h != source.h) return {};
    constexpr int kAcross = kSide * kTimes, kSamples = 4;  // a side of the result; so many samples of a texel of it, each way
    constexpr float kLine = 0.6f, kWide = 1.55f * kTimes, kMoved = 0.9f * kTimes, kShadow = 74;  // the line, in texels of the icon; the rim; its shadow, to the right and down
    // colours multiplied with the opacity
    using Texel = std::array<float, 4>;
    auto texel = [&](int x, int y) -> Texel {
        if (x < 0 || y < 0 || x >= from.w || y >= from.h) return {};
        const uint32_t t = from.pixels[size_t(y) * from.w + x];
        const float a = float(t >> 24) / 255;
        return {float(t & 255) * a, float(t >> 8 & 255) * a, float(t >> 16 & 255) * a, a};
    };
    auto sample = [&](float x, float y) {
        const float in = source.part.empty() ? std::numeric_limits<float>::max() : inside(source.part, x, y);
        if (in < 0) return Texel{};
        const int x0 = int(std::floor(x - 0.5f)), y0 = int(std::floor(y - 0.5f));
        const float r = x - 0.5f - float(x0), d = y - 0.5f - float(y0);
        const Texel a = texel(x0, y0), b = texel(x0 + 1, y0), c = texel(x0, y0 + 1), e = texel(x0 + 1, y0 + 1);
        Texel s;
        for (int i = 0; i < 4; i++) s[i] = (a[i] * (1 - r) + b[i] * r) * (1 - d) + (c[i] * (1 - r) + e[i] * r) * d;
        if (in < kLine * head.scale)
            for (int i = 0; i < 3; i++) s[i] = source.line[i] * s[3];
        return s;
    };
    const float c = std::cos(head.angle) * head.scale, s = std::sin(head.angle) * head.scale;
    std::vector<Texel> drawn(size_t(kAcross) * kAcross);
    std::vector<float> part(drawn.size());
    for (int y = 0; y < kAcross; y++)
        for (int x = 0; x < kAcross; x++) {
            Texel& to = drawn[size_t(y) * kAcross + x];
            for (int n = 0; n < kSamples * kSamples; n++) {
                const float u = (float(x) + (float(n % kSamples) + 0.5f) / kSamples) / kTimes, v = (float(y) + (float(n / kSamples) + 0.5f) / kSamples) / kTimes;
                const Texel one = sample(head.x + c * u - s * v, head.y + s * u + c * v);
                for (int i = 0; i < 4; i++) to[i] += one[i] / (kSamples * kSamples);
            }
            // (sixteen parts don't make exactly 1)
            part[size_t(y) * kAcross + x] = to[3] > 0.999f ? 1 : to[3];
        }
    const std::vector<float> away = away_from(part, kAcross, kAcross);
    auto rim = [&](float x, float y) {
        x = std::clamp(x, 0.0f, float(kAcross - 1)), y = std::clamp(y, 0.0f, float(kAcross - 1));
        const int x0 = std::min(int(x), kAcross - 2), y0 = std::min(int(y), kAcross - 2);
        const float r = x - float(x0), d = y - float(y0), *a = &away[size_t(y0) * kAcross + x0];
        return std::clamp(0.5f + kWide - ((a[0] * (1 - r) + a[1] * r) * (1 - d) + (a[kAcross] * (1 - r) + a[kAcross + 1] * r) * d), 0.0f, 1.0f);
    };
    std::vector<uint32_t> out(drawn.size());
    for (int y = 0; y < kAcross; y++)
        for (int x = 0; x < kAcross; x++) {
            // the head on the rim on the shadow
            const size_t i = size_t(y) * kAcross + x;
            const float on = part[i], around = rim(float(x), float(y)) * (1 - on);
            const float below = head.shadow ? rim(float(x) - kMoved, float(y) - kMoved) * (1 - on - around) : 0;
            const float all = on + around + below;
            uint32_t& to = out[i];
            to = uint32_t(all * 255 + 0.5f) << 24;
            // what is empty has the colour beside it, as it is filtered with that
            for (int k = 0; k < 3; k++) {
                const float color = all > 0 ? (drawn[i][k] + head.rim[k] * around + kShadow * below) / all : head.shadow ? kShadow : head.rim[k];
                to |= uint32_t(std::clamp(color, 0.0f, 255.0f) + 0.5f) << 8 * k;
            }
        }
    return out;
}

}  // namespace redraw
