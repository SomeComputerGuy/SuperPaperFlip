#include "letters.h"

#include "kanji.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace letters {
namespace {

constexpr int kBand = 64, kReach = 20;  // rows made at once, and rows around them that have a say
constexpr int kPasses = 3;              // the later ones add what a letter lacks when it is made small again
constexpr float kGain = 0.7f, kFaintest = 0.06f;

struct Grey {
    int w, h;
    std::vector<float> v;
    Grey(int wide, int high) : w(wide), h(high), v(size_t(wide) * size_t(high)) {}
    float* row(int y) { return &v[size_t(y) * size_t(w)]; }
    const float* row(int y) const { return &v[size_t(y) * size_t(w)]; }
};

// The sum of the points around each one with these weights, 0 outside, first along the rows, then along the columns.
template <size_t N>
Grey weighed(const Grey& in, const std::array<float, N>& weights) {
    constexpr int kSide = int(N / 2);
    Grey across(in.w, in.h), out(in.w, in.h);
    for (int y = 0; y < in.h; y++)
        for (int i = -kSide; i <= kSide; i++) {
            const float *from = in.row(y), k = weights[size_t(i + kSide)];
            float* to = across.row(y);
            for (int x = std::max(0, -i); x < in.w - std::max(0, i); x++) to[x] += k * from[x + i];
        }
    for (int y = 0; y < in.h; y++)
        for (int i = std::max(-kSide, -y); i <= std::min(kSide, in.h - 1 - y); i++) {
            const float *from = across.row(y + i), k = weights[size_t(i + kSide)];
            float* to = out.row(y);
            for (int x = 0; x < in.w; x++) to[x] += k * from[x];
        }
    return out;
}

template <size_t N>
std::array<float, N> bell(float size) {
    std::array<float, N> k;
    float sum = 0;
    for (size_t i = 0; i < N; i++) sum += k[i] = std::exp(-0.5f * float((int(i) - int(N / 2)) * (int(i) - int(N / 2))) / (size * size));
    for (float& v : k) v /= sum;
    return k;
}

// how dark the darkest point near each one is: a faint line stays a faint line
Grey ink(const Grey& in) {
    constexpr int kNear = 2;
    Grey across(in.w, in.h), out(in.w, in.h);
    for (int y = 0; y < in.h; y++)
        for (int x = 0; x < in.w; x++) across.row(y)[x] = *std::max_element(in.row(y) + std::max(0, x - kNear), in.row(y) + std::min(in.w, x + kNear + 1));
    for (int y = 0; y < in.h; y++)
        for (int i = std::max(0, y - kNear); i <= std::min(in.h - 1, y + kNear); i++)
            for (int x = 0; x < in.w; x++) out.row(y)[x] = std::max(out.row(y)[x], across.row(i)[x]);
    return weighed(out, bell<7>(1));
}

// kTimes as large, on smooth curves (Catmull and Rom's)
Grey larger(const Grey& in) {
    std::array<std::array<float, 4>, kTimes> k;
    std::array<int, kTimes> first;
    for (int i = 0; i < kTimes; i++) {
        const float at = (float(i) + 0.5f) / kTimes - 0.5f, whole = std::floor(at), t = at - whole;
        first[size_t(i)] = int(whole) - 1;
        k[size_t(i)] = {((-0.5f * t + 1) * t - 0.5f) * t, (1.5f * t - 2.5f) * t * t + 1, ((-1.5f * t + 2) * t + 0.5f) * t, (0.5f * t - 0.5f) * t * t};
    }
    Grey across(in.w * kTimes, in.h), out(in.w * kTimes, in.h * kTimes);
    for (int y = 0; y < in.h; y++)
        for (int i = 0; i < kTimes; i++)
            for (int n = 0; n < 4; n++) {
                const int by = first[size_t(i)] + n;
                for (int x = std::max(0, -by); x < in.w - std::max(0, by); x++) across.row(y)[x * kTimes + i] += k[size_t(i)][size_t(n)] * in.row(y)[x + by];
            }
    for (int y = 0; y < out.h; y++)
        for (int n = 0; n < 4; n++) {
            const int from = y / kTimes + first[size_t(y % kTimes)] + n;
            if (from < 0 || from >= in.h) continue;
            for (int x = 0; x < out.w; x++) out.row(y)[x] += k[size_t(y % kTimes)][size_t(n)] * across.row(from)[x];
        }
    return out;
}

// What is darker than half of the ink there, with an edge one point wide.
Grey drawn(const Grey& field, const Grey& ink) {
    Grey out(field.w, field.h);
    for (int y = 0; y < field.h; y++) {
        const float *at = field.row(y), *up = field.row(std::max(0, y - 1)), *down = field.row(std::min(field.h - 1, y + 1)), *full = ink.row(y);
        for (int x = 0; x < field.w; x++) {
            if (at[x] <= kFaintest) continue;
            const float dx = at[std::min(field.w - 1, x + 1)] - at[std::max(0, x - 1)], dy = down[x] - up[x];
            const float slope = std::max(0.5f * std::sqrt(dx * dx + dy * dy), 1e-3f);
            out.row(y)[x] = std::min(full[x], 1.f) * std::clamp((at[x] - 0.5f * full[x]) / slope + 0.5f, 0.f, 1.f);
        }
    }
    return out;
}

float mean(const Grey& of, int x, int y, int times) {
    float sum = 0;
    for (int i = 0; i < times; i++)
        for (int j = 0; j < times; j++) sum += of.row(y * times + i)[x * times + j];
    return sum / float(times * times);
}

void band(const std::vector<uint8_t>& in, int w, int h, int from, int to, uint8_t* large) {
    const int first = std::max(0, from - kReach);
    Grey small(w, std::min(h, to + kReach) - first);
    for (size_t i = 0; i < small.v.size(); i++) small.v[i] = float(in[size_t(first) * size_t(w) + i]) / 255;
    const Grey full = larger(ink(small));
    Grey aim = small, out(0, 0);
    for (int pass = 0; pass < kPasses; pass++) {
        if (pass)
            for (int y = 0; y < small.h; y++)
                for (int x = 0; x < w; x++) aim.row(y)[x] += kGain * (small.row(y)[x] - mean(out, x, y, kTimes));
        out = drawn(larger(weighed(aim, bell<5>(0.6f))), full);
    }
    for (int y = from * kTimes; y < to * kTimes; y++)
        for (int x = 0; x < out.w; x++) large[size_t(y) * size_t(out.w) + size_t(x)] = uint8_t(255 * out.row(y - first * kTimes)[x] + 0.5f);
}

}  // namespace

std::vector<uint8_t> levels(uint64_t texture, const std::vector<uint8_t>& in, int w, int h) {
    static_assert(kTimes == 4);  // three levels
    std::vector<uint8_t> out(21 * in.size());
    uint8_t *large = out.data(), *half = large + 16 * in.size();
    std::copy(in.begin(), in.end(), out.end() - std::ptrdiff_t(in.size()));
    for (int y = 0; y < h; y += kBand) {
        const int to = std::min(h, y + kBand);
        const auto row = [&](int i) { return in.begin() + std::ptrdiff_t(i) * w; };
        if (std::any_of(row(std::max(0, y - 2)), row(std::min(h, to + 2)), [](uint8_t v) { return v != 0; })) band(in, w, h, y, to, large);
    }
    const size_t wide = size_t(w) * kTimes;
    kanji::draw(texture, large, int(wide), kTimes);
    for (size_t y = 0; y < size_t(h) * kTimes / 2; y++)
        for (size_t x = 0; x < wide / 2; x++) {
            const uint8_t* p = large + 2 * y * wide + 2 * x;
            half[y * wide / 2 + x] = uint8_t((p[0] + p[1] + p[wide] + p[wide + 1] + 2) / 4);
        }
    return out;
}

}  // namespace letters
