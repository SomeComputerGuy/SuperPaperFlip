#include <algorithm>
#include <cmath>
#include <memory>

#include "pixels.h"

extern "C" {
#include <potracelib.h>
}

#define STBTT_assert(x) ((void)0)
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include <stb_truetype.h>
#pragma GCC diagnostic pop

namespace redraw {
namespace {

constexpr float kFine = 32;  // stb_truetype takes whole numbers

// `around`: how far the drawing starts from where the lines have 0
std::vector<uint8_t> filled(std::vector<stbtt_vertex>& lines, int w, int h, int around) {
    std::vector<uint8_t> out(size_t(w) * h * kTimes * kTimes);
    if (lines.empty()) return out;
    stbtt__bitmap to{w * kTimes, h * kTimes, w * kTimes, out.data()};
    stbtt_Rasterize(&to, 0.1f, lines.data(), int(lines.size()), kTimes / kFine, kTimes / kFine, 0, 0, around * kTimes, around * kTimes, 0, nullptr);
    return out;
}

}  // namespace

std::vector<uint8_t> filled(const std::vector<std::array<float, 2>>& corners, int w, int h) {
    std::vector<stbtt_vertex> lines;
    for (size_t i = 0; i <= corners.size() && !corners.empty(); i++) {
        stbtt_vertex v{};
        v.type = i ? STBTT_vline : STBTT_vmove;
        v.x = stbtt_vertex_type(std::lround(corners[i % corners.size()][0] * kFine)), v.y = stbtt_vertex_type(std::lround(corners[i % corners.size()][1] * kFine));
        lines.push_back(v);
    }
    return filled(lines, w, h, 0);
}

std::vector<uint8_t> outline(const Drawing& d) {
    constexpr int kAround = 8;       // texels added on each side, so that a shape goes on behind the edge of its picture
    constexpr double kRound = 1.0;   // how willingly potrace makes a corner round
    constexpr int kBits = 8 * sizeof(potrace_word);
    const int wide = d.w + 2 * kAround, high = d.h + 2 * kAround, words = (wide + kBits - 1) / kBits;
    auto mirrored = [](int v, int size) { return std::clamp(v < 0 ? -1 - v : v >= size ? 2 * size - 1 - v : v, 0, size - 1); };
    std::vector<potrace_word> bits(size_t(words) * high);
    for (int y = 0; y < high; y++)
        for (int x = 0; x < wide; x++)
            if (d.texels[size_t(mirrored(y - kAround, d.h)) * d.w + mirrored(x - kAround, d.w)] >> 31) bits[size_t(y) * words + x / kBits] |= potrace_word(1) << (kBits - 1 - x % kBits);
    const potrace_bitmap_t map{wide, high, words, bits.data()};
    const std::unique_ptr<potrace_param_t, decltype(&potrace_param_free)> how(potrace_param_default(), potrace_param_free);
    if (!how) return {};
    how->turdsize = 0;
    how->alphamax = kRound;
    const std::unique_ptr<potrace_state_t, decltype(&potrace_state_free)> traced(potrace_trace(how.get(), &map), potrace_state_free);
    if (!traced || traced->status != POTRACE_STATUS_OK) return {};

    std::vector<stbtt_vertex> lines;
    auto add = [&](int type, const potrace_dpoint_t& to, const potrace_dpoint_t& a = {}, const potrace_dpoint_t& b = {}) {
        auto fine = [](double v) { return stbtt_vertex_type(std::lround(v * kFine)); };
        stbtt_vertex v{};
        v.type = (unsigned char)type;
        v.x = fine(to.x), v.y = fine(to.y), v.cx = fine(a.x), v.cy = fine(a.y), v.cx1 = fine(b.x), v.cy1 = fine(b.y);
        lines.push_back(v);
    };
    for (const potrace_path_t* p = traced->plist; p; p = p->next) {
        const potrace_curve_t& c = p->curve;
        add(STBTT_vmove, c.c[c.n - 1][2]);
        for (int i = 0; i < c.n; i++) {
            if (c.tag[i] == POTRACE_CORNER) add(STBTT_vline, c.c[i][1]), add(STBTT_vline, c.c[i][2]);
            else add(STBTT_vcubic, c.c[i][2], c.c[i][0], c.c[i][1]);
        }
    }
    return filled(lines, d.w, d.h, kAround);
}

}  // namespace redraw
