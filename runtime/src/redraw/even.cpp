#include "even.h"

#include <algorithm>
#include <cmath>

#include "painted.h"

namespace redraw {
namespace {

using Color4 = std::array<float, 4>;  // colours times opacity, 0 to 255

float apart(const Color4& a, const Color4& b) {
    float most = 0;
    for (size_t k = 0; k < 4; k++) most = std::max(most, std::abs(a[k] - b[k]));
    return most;
}

// The colours that are not just a mixture of two others beside them.
std::vector<Color4> palette(const std::vector<Color4>& texels, int w, int h) {
    constexpr size_t kMost = 24;
    constexpr float kSame = 18, kMixture = 22;
    std::vector<Color4> sorted = texels;
    std::ranges::sort(sorted);
    struct Used {
        Color4 color;
        int count;
    };
    std::vector<Used> all, some;
    for (const Color4& c : sorted)
        if (!all.empty() && all.back().color == c) all.back().count++;
        else all.push_back({c, 1});
    std::ranges::stable_sort(all, std::greater{}, &Used::count);
    for (const Used& u : all) {  // near ones are one colour, that the packing has changed
        const auto near = std::ranges::min_element(some, {}, [&](const Used& s) { return apart(s.color, u.color); });
        if (near == some.end() || apart(near->color, u.color) > kSame) some.push_back(u);
        else near->count += u.count;
    }
    std::erase_if(some, [&](const Used& u) { return float(u.count) < std::max(3.0f, 0.0015f * float(w * h)); });
    if (some.size() > kMost) some.resize(kMost);
    std::vector<size_t> of;
    for (const Color4& t : texels) of.push_back(size_t(std::ranges::min_element(some, {}, [&](const Used& u) { return apart(u.color, t); }) - some.begin()));
    std::vector<Color4> out;
    for (size_t i = 0; i < some.size(); i++) {
        bool solid = false, mixture = false;  // solid: 2 x 2 texels of it somewhere
        for (int y = 0; y < h && !solid; y++)
            for (int x = 0; x < w && !solid; x++) {
                const auto at = [&](int a, int b) { return of[size_t(std::max(b, 0)) * w + size_t(std::max(a, 0))] == i; };
                solid = at(x, y) && at(x - 1, y) && at(x, y - 1) && at(x - 1, y - 1);
            }
        for (size_t a = 0; a < some.size() && !mixture; a++)
            for (size_t b = 0; b < a && !mixture; b++) {
                if (a == i || b == i) continue;
                float far = 0, along = 0;
                for (size_t k = 0; k < 4; k++) {
                    const float d = some[b].color[k] - some[a].color[k];
                    far += d * d, along += (some[i].color[k] - some[a].color[k]) * d;
                }
                const float t = along / far;
                Color4 c;
                for (size_t k = 0; k < 4; k++) c[k] = some[a].color[k] + t * (some[b].color[k] - some[a].color[k]);
                mixture = t > 0.1f && t < 0.9f && apart(c, some[i].color) < kMixture;
            }
        if (solid || !mixture) out.push_back(some[i].color);
    }
    return out;
}

constexpr int kFine = 16, kReach = 5;  // places per texel; so many texels to each side count
using Weights = std::array<std::array<float, 2 * kReach>, kFine>;

// Of the texels around each place in a texel, from the one kReach - 1 before it on: a cubic curve through them, blurred.
Weights weights(float blur) {
    constexpr int kSteps = 6 * kFine;
    std::vector<float> bell;
    for (int i = -kSteps; i <= kSteps; i++) bell.push_back(std::exp(-0.5f * float(i * i) / (blur * kFine * blur * kFine)));
    const auto cubic = [](float x) {
        constexpr float a = -0.75f;
        x = std::abs(x);
        return x < 1 ? ((a + 2) * x - (a + 3)) * x * x + 1 : x < 2 ? ((a * x - 5 * a) * x + 8 * a) * x - 4 * a : 0.0f;
    };
    Weights out{};
    for (int f = 0; f < kFine; f++) {
        float sum = 0;
        for (int n = 0; n < 2 * kReach; n++) {
            for (int i = -kSteps; i <= kSteps; i++) out[size_t(f)][size_t(n)] += bell[size_t(i + kSteps)] * cubic((float(f + i) + 0.5f) / kFine - 0.5f - float(n - kReach + 1));
            sum += out[size_t(f)][size_t(n)];
        }
        for (float& v : out[size_t(f)]) v /= sum;
    }
    return out;
}

}  // namespace

std::vector<uint32_t> even_colors(const Drawing& d, float blur) {
    std::vector<Color4> texels;
    for (const uint32_t t : d.texels) {
        const float a = float(t >> 24);
        texels.push_back({std::round(float(t & 255) * a / 255), std::round(float(t >> 8 & 255) * a / 255), std::round(float(t >> 16 & 255) * a / 255), a});
    }
    const std::vector<Color4> colors = palette(texels, d.w, d.h);
    if (colors.empty()) return {};
    const Weights weight = weights(blur);
    const size_t wide = size_t(d.w) * kFine;
    std::vector<Color4> across(wide * size_t(d.h));  // first along the rows
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++)
            for (int n = 0; n < 2 * kReach; n++) {
                const Color4& from = texels[size_t(y) * d.w + size_t(std::clamp(x + n - kReach + 1, 0, d.w - 1))];
                for (size_t f = 0; f < kFine; f++)
                    for (size_t k = 0; k < 4; k++) across[size_t(y) * wide + size_t(x) * kFine + f][k] += weight[f][size_t(n)] * from[k];
            }
    constexpr int kPart = kFine / kTimes;
    const int w = d.w * kTimes, h = d.h * kTimes;
    std::vector<uint32_t> out(size_t(w) * h);
    std::vector<Color4> row(wide), sum(static_cast<size_t>(w));
    for (int y = 0; y < h; y++) {
        std::ranges::fill(sum, Color4{});
        for (int j = 0; j < kPart; j++) {
            const int place = y * kPart + j, texel = place / kFine;
            std::ranges::fill(row, Color4{});
            for (int n = 0; n < 2 * kReach; n++) {
                const Color4* const from = &across[size_t(std::clamp(texel + n - kReach + 1, 0, d.h - 1)) * wide];
                const float much = weight[size_t(place % kFine)][size_t(n)];
                for (size_t x = 0; x < wide; x++)
                    for (size_t k = 0; k < 4; k++) row[x][k] += much * from[x][k];
            }
            for (size_t x = 0; x < wide; x++) {
                const Color4* nearest = nullptr;
                float least = 1e18f;
                for (const Color4& c : colors) {
                    float far = 0;
                    for (size_t k = 0; k < 4; k++) far += (row[x][k] - c[k]) * (row[x][k] - c[k]);
                    if (far < least) least = far, nearest = &c;
                }
                for (size_t k = 0; k < 4; k++) sum[x / kPart][k] += (*nearest)[k] / (kPart * kPart);
            }
        }
        for (int x = 0; x < w; x++) {
            const Color4& c = sum[size_t(x)];
            uint32_t t = uint32_t(c[3] + 0.5f) << 24;
            for (size_t k = 0; k < 3; k++) t |= uint32_t(std::min(c[k] * 255 / std::max(c[3], 1.0f), 255.0f) + 0.5f) << 8 * k;
            out[size_t(y) * w + x] = t;
        }
    }
    color_empty(out, w, h);
    return out;
}

}  // namespace redraw
