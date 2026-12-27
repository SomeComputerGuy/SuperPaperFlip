#include "shapes.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace shapes {
namespace {

// How much of each small texel lies in a rectangle with round corners, in 255 steps: kTimes * w wide.
std::vector<uint8_t> filled(const Round& r, int w, int h) {
    std::vector<uint8_t> out(size_t(w) * h * kTimes * kTimes);
    const float mx = (r.left + r.right) / 2, my = (r.top + r.bottom) / 2;
    for (int y = 0; y < h * kTimes; y++)
        for (int x = 0; x < w * kTimes; x++) {
            const float dx = std::fabs((float(x) + 0.5f) / kTimes - mx) - (r.right - r.left) / 2 + r.radius;
            const float dy = std::fabs((float(y) + 0.5f) / kTimes - my) - (r.bottom - r.top) / 2 + r.radius;
            const float outside = std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) + std::min(std::max(dx, dy), 0.0f) - r.radius;
            out[size_t(y) * w * kTimes + x] = uint8_t(std::lround(255 * std::clamp(0.5f - outside * kTimes, 0.0f, 1.0f)));
        }
    return out;
}

}  // namespace

std::vector<uint32_t> paint(std::span<const Layer> layers, int w, int h) {
    std::vector<uint32_t> out(size_t(w) * h * kTimes * kTimes);
    for (const Layer& l : layers) {
        const std::vector<uint8_t> part = filled(l.shape, w, h);
        for (size_t i = 0; i < out.size(); i++) {
            const uint32_t below = out[i] >> 24, above = part[i];
            if (!(l.color >> 24)) {
                out[i] = (out[i] & 0xFFFFFF) | below * (255 - above) / 255 << 24;
                continue;
            }
            const uint32_t left = below * (255 - above), sum = left + 255 * above;  // of both, in 255 * 255 steps
            if (!sum) {
                if (&l == &layers.front()) out[i] = l.color & 0xFFFFFF;  // filtered with its neighbours, so not black
                continue;
            }
            uint32_t v = (sum + 127) / 255 << 24;
            for (int c = 0; c < 24; c += 8) v |= ((out[i] >> c & 255) * left + (l.color >> c & 255) * 255 * above + sum / 2) / sum << c;
            out[i] = v;
        }
    }
    return out;
}

std::vector<uint32_t> paint(const Tail& tail, int w, int h) {
    std::vector<uint32_t> out(size_t(w) * h * kTimes * kTimes);
    // the lines moved inwards by the radius meet in the middle of the tip
    const float long_left = std::hypot(tail.x - tail.left, tail.y), long_right = std::hypot(tail.right - tail.x, tail.y);
    const float lx = (tail.x - tail.left) / long_left, ly = tail.y / long_left, rx = (tail.right - tail.x) / long_right, ry = tail.y / long_right;  // along them
    const float down = lx * ry + rx * ly;  // sine of the angle between them
    const float mx = tail.x + tail.radius * (rx - lx) / down, my = tail.y - tail.radius * (ly + ry) / down;
    for (int y = 0; y < h * kTimes; y++)
        for (int x = 0; x < w * kTimes; x++) {
            const float dx = (float(x) + 0.5f) / kTimes - mx, dy = (float(y) + 0.5f) / kTimes - my;
            const float left = dy * lx - dx * ly, right = dx * ry + dy * rx;  // outside of the moved lines
            const bool beside_left = dx * lx + dy * ly <= 0, beside_right = dy * ry - dx * rx <= 0;
            const float outside = std::max(left, right) <= 0 || (left >= right ? beside_left : beside_right) ? std::max(left, right) : std::hypot(dx, dy);
            const float part = std::clamp(0.5f - (outside - tail.radius) * kTimes, 0.0f, 1.0f);
            out[size_t(y) * w * kTimes + x] = (tail.color & 0xFFFFFF) | uint32_t(std::lround(255 * part)) << 24;
        }
    return out;
}

namespace {

constexpr uint32_t rgb(uint32_t r, uint32_t g, uint32_t b) { return r | g << 8 | b << 16 | 0xFF000000; }

// The pieces of the game's sptexture.tpl, measured from its pictures.
struct TailPiece {
    uint64_t hash;
    Tail tail;
};
constexpr TailPiece kTails[] = {
    {0x48cdbed6e4be1fb8, {7.28f, 37.36f, 22.19f, 49.97f, 0.8f, rgb(230, 230, 230)}},
    {0x5817f0cffab9a5c1, {0.9f, 47.5f, 22.16f, 66.5f, 1.2f, rgb(0, 0, 0)}},  // the edge around a tail
    {0xd8d7dfd5966280f6, {5.61f, 39.14f, 22.16f, 56.15f, 0.9f, rgb(74, 50, 101)}},
};

constexpr uint64_t kBubble = 0xd53782bc0e5bc0da;
constexpr Layer kBubbleLayers[] = {{{7, 4, 225, 59.5f, 5.5f}, rgb(0, 0, 0)}, {{9.4f, 6.4f, 222.6f, 54.8f, 3}, rgb(230, 228, 230)}};

// Four corners each, the shape's middle is where they meet: upper left, lower left, upper right, lower right. The second
// four have a hole in the middle.
constexpr uint64_t kRing[] = {0x88d84265810d6f3e, 0xe97e781f0c917acf, 0x189575afe733cc82, 0xd4c5812b525d450c,
                              0x8bc03846683257a5, 0xe80237e4a9cf042c, 0xba42f8121d3b3bc5, 0xd055a8ad0093f050};
constexpr Layer kRingLayers[] = {
    {{-21.625f, -21.625f, 21.625f, 21.625f, 21.625f}, rgb(123, 123, 123)},  // its shadow: outside at the lower right ...
    {{-20.724f, -21.224f, 18.224f, 17.724f, 19.474f}, rgb(205, 203, 205)},
    {{-15.72f, -15.595f, 12.67f, 12.795f, 14.195f}, rgb(125, 125, 125)},     // ... and inside at the upper left
    {{-12.125f, -12.125f, 12.125f, 12.125f, 12.125f}, rgb(0, 13, 101)}};
constexpr uint64_t kBox[] = {0x7cfebb6f462f5fdc, 0x4caf4f8f73d88b6b, 0xebc7f178aa6688c0, 0x81870d8556fa36cd,
                             0x1cadb0fb41e43f40, 0x46ad7aa56bdac703, 0xd9402db769dfb639, 0xd92e0ce53b964d5d};
constexpr Layer kBoxLayers[] = {{{-21, -21, 21, 21, 9.25f}, rgb(230, 228, 230)}, {{-13, -13, 13, 13, 4.5f}, rgb(16, 22, 74)}};

std::vector<uint32_t> corner(std::span<const Layer> layers, ptrdiff_t place, int w, int h) {
    std::vector<Layer> at(layers.begin(), layers.end());
    for (Layer& l : at) {
        const float x = place & 2 ? 0 : float(w), y = place & 1 ? 0 : float(h);
        l.shape.left += x, l.shape.right += x, l.shape.top += y, l.shape.bottom += y;
    }
    if (place & 4) at.back().color = 0;
    return paint(at, w, h);
}

std::vector<uint32_t> piece(uint64_t hash, int w, int h) {
    if (hash == kBubble) return paint(kBubbleLayers, w, h);
    for (const TailPiece& t : kTails)
        if (t.hash == hash) return paint(t.tail, w, h);
    if (const auto at = std::ranges::find(kRing, hash); at != std::end(kRing)) return corner(kRingLayers, at - kRing, w, h);
    if (const auto at = std::ranges::find(kBox, hash); at != std::end(kBox)) return corner(kBoxLayers, at - kBox, w, h);
    return {};
}

// Four texels become one; each counts as much as it is there.
std::vector<uint32_t> halved(const std::vector<uint32_t>& large, int w, int h) {
    std::vector<uint32_t> out(large.size() / 4);
    for (int y = 0; y < h / 2; y++)
        for (int x = 0; x < w / 2; x++) {
            const uint32_t* a = &large[size_t(2 * y) * w + 2 * x];
            const uint32_t from[4] = {a[0], a[1], a[w], a[w + 1]};
            uint32_t alpha = 0, sum[3]{};
            for (uint32_t v : from) alpha += v >> 24;
            for (uint32_t v : from)
                for (int c = 0; c < 3; c++) sum[c] += (v >> 8 * c & 255) * (alpha ? v >> 24 : 1);
            const uint32_t all = alpha ? alpha : 4;
            uint32_t v = (alpha + 2) / 4 << 24;
            for (int c = 0; c < 3; c++) v |= (sum[c] + all / 2) / all << 8 * c;
            out[size_t(y) * (w / 2) + x] = v;
        }
    return out;
}

}  // namespace

bool known(uint64_t hash) {
    return hash == kBubble || std::ranges::find(kTails, hash, &TailPiece::hash) != std::end(kTails) || std::ranges::find(kRing, hash) != std::end(kRing) ||
           std::ranges::find(kBox, hash) != std::end(kBox);
}

std::vector<uint8_t> levels(uint64_t hash, const uint32_t* texels, int w, int h) {
    std::vector<uint32_t> all, now = piece(hash, w, h);
    if (now.empty()) return {};
    for (int times = kTimes; times > 1; times /= 2) {
        all.insert(all.end(), now.begin(), now.end());
        now = halved(now, w * times, h * times);
    }
    all.insert(all.end(), texels, texels + size_t(w) * h);
    std::vector<uint8_t> out(all.size() * 4);
    std::memcpy(out.data(), all.data(), out.size());
    return out;
}

}  // namespace shapes
