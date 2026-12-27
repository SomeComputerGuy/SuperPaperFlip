#include "letters.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace letters {
namespace {

// weights of the four nearest points for one a quarter of the way to the next
constexpr float kNear[4] = {-0.0703125f, 0.8671875f, 0.2265625f, -0.0234375f};
constexpr int kBand = 64, kReach = 8;  // rows made at once, and rows around them that have a say

float step(float v) { return std::min(1.f, std::max(0.f, 2 * v - 0.5f)); }

void doubled(const float* in, int n, std::ptrdiff_t by, float* before, float* after) {
    for (int i = 0; i < n; i++) {
        const float a = in[i - 2 * by], b = in[i - by], c = in[i], d = in[i + by], e = in[i + 2 * by];
        before[i] = a * kNear[3] + b * kNear[2] + c * kNear[1] + d * kNear[0];
        after[i] = b * kNear[0] + c * kNear[1] + d * kNear[2] + e * kNear[3];
    }
}

// Four passes: each adds what the picture lacks when it is made small again and compared with the original.
void band(const uint8_t* in, int w, int h, int from, int to, uint8_t* out) {
    const int first = std::max(0, from - kReach), rows = std::min(h, to + kReach) - first, wide = w + 4;
    const size_t n = (size_t)wide * (rows + 4);
    std::vector<float> all(8 * n);
    float *small = &all[0], *left = small + n, *mid[2] = {left + n, left + 2 * n}, *big[4];
    for (int k = 0; k < 4; k++) big[k] = mid[1] + (k + 1) * n;
    const auto at = [&](float* p, int y) { return p + (size_t)(y + 2) * wide + 2; };
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < w; x++) at(small, y)[x] = in[(size_t)(first + y) * w + x] / 255.f;
    std::copy(small, small + n, left);
    std::vector<float> more(2 * (size_t)w);
    for (int pass = 0; pass < 4; pass++) {
        if (pass)
            for (size_t i = 0; i < n; i++) left[i] = small[i] - (step(big[0][i]) + step(big[1][i]) + step(big[2][i]) + step(big[3][i])) / 4;
        for (int y = 0; y < rows; y++) doubled(at(left, y), w, 1, at(mid[0], y), at(mid[1], y));
        for (int k = 0; k < 2; k++)
            for (int y = 0; y < rows; y++) {
                float *up = &more[0], *down = &more[w], *a = at(big[k], y), *b = at(big[k + 2], y);
                doubled(at(mid[k], y), w, wide, up, down);
                for (int x = 0; x < w; x++) a[x] = std::min(1.f, std::max(0.f, a[x] + up[x])), b[x] = std::min(1.f, std::max(0.f, b[x] + down[x]));
            }
    }
    for (int y = from; y < to; y++)
        for (int k = 0; k < 4; k++) {
            const float* p = at(big[k], y - first);
            uint8_t* o = out + (size_t)(2 * y + k / 2) * 2 * w + k % 2;
            for (int x = 0; x < w; x++) o[2 * x] = (uint8_t)(255 * step(p[x]) + 0.5f);
        }
}

}  // namespace

void enlarge(const uint8_t* in, int w, int h, uint8_t* out) {
    std::fill(out, out + (size_t)w * h * 4, (uint8_t)0);
    for (int y = 0; y < h; y += kBand) {
        const uint8_t *from = in + (size_t)std::max(0, y - 2) * w, *to = in + (size_t)std::min(h, y + kBand + 2) * w;
        if (std::any_of(from, to, [](uint8_t v) { return v != 0; })) band(in, w, h, y, std::min(h, y + kBand), out);
    }
}

}  // namespace letters
