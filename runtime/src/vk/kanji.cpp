#include "kanji.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace kanji {
namespace {

constexpr uint64_t kSheet = 0x867014400E5BF378;
constexpr int kCell = 24, kColumns = 21, kUnits = 32;
constexpr int kRows = 8, kSteps = 6;  // looked at in a point; lines for a curve

// For each kanji its cell, how many outlines it has, and for each of these how many points: x * 2, + 1 if the outline goes
// through it, and y. They are those of TrueType, in 1/kUnits of a point of the sheet.
constexpr int16_t kOutlines[] = {
#include "kanji.inc"
};

struct Point { float x, y; };

std::vector<Point> line_of(const int16_t* from, int count, float scale) {
    const auto on = [&](int i) { return from[2 * (i % count)] & 1; };
    const auto at = [&](int i) { return Point{float(from[2 * (i % count)] >> 1) * scale, float(from[2 * (i % count) + 1]) * scale}; };
    const auto between = [](Point a, Point b) { return Point{(a.x + b.x) / 2, (a.y + b.y) / 2}; };
    std::vector<Point> line;
    for (int i = 0; i < count; i++) {
        if (on(i)) {
            line.push_back(at(i));
            continue;
        }
        const Point a = on(i + count - 1) ? at(i + count - 1) : between(at(i + count - 1), at(i)), b = at(i), c = on(i + 1) ? at(i + 1) : between(b, at(i + 1));
        for (int n = 1; n <= kSteps; n++) {
            const float t = float(n) / kSteps, s = 1 - t;
            line.push_back({s * s * a.x + 2 * s * t * b.x + t * t * c.x, s * s * a.y + 2 * s * t * b.y + t * t * c.y});
        }
    }
    return line;
}

// Everything that the lines go around, also where they overlap; `size` points a side.
void fill(const std::vector<std::vector<Point>>& lines, int size, uint8_t* out, int wide) {
    std::vector<float> cover(size_t(size) + 1);
    std::vector<std::pair<float, int>> cuts;
    for (int y = 0; y < size; y++) {
        std::fill(cover.begin(), cover.end(), 0.f);
        for (int row = 0; row < kRows; row++) {
            const float at = float(y) + (float(row) + 0.5f) / kRows;
            cuts.clear();
            for (const std::vector<Point>& line : lines)
                for (size_t i = 0; i < line.size(); i++) {
                    const Point a = line[i], b = line[(i + 1) % line.size()];
                    if ((a.y <= at) != (b.y <= at)) cuts.push_back({a.x + (at - a.y) / (b.y - a.y) * (b.x - a.x), a.y < b.y ? 1 : -1});
                }
            std::sort(cuts.begin(), cuts.end());
            for (size_t i = 0, turns = 0; i + 1 < cuts.size(); i++) {
                turns += size_t(cuts[i].second);
                if (!turns) continue;
                const float from = std::max(cuts[i].first, 0.f), to = std::min(cuts[i + 1].first, float(size));
                for (int x = int(from); float(x) < to; x++) cover[size_t(x)] += std::min(to, float(x + 1)) - std::max(from, float(x));
            }
        }
        for (int x = 0; x < size; x++) out[ptrdiff_t(y) * wide + x] = uint8_t(255 * std::min(cover[size_t(x)] / kRows, 1.f) + 0.5f);
    }
}

}  // namespace

void draw(uint64_t texture, uint8_t* out, int wide, int times) {
    if (texture != kSheet) return;
    for (const int16_t* p = std::begin(kOutlines); p != std::end(kOutlines);) {
        const int cell = *p++;
        std::vector<std::vector<Point>> lines(size_t(*p++));
        for (std::vector<Point>& line : lines) {
            const int count = *p++;
            line = line_of(p, count, float(times) / kUnits);
            p += 2 * count;
        }
        fill(lines, kCell * times, out + (ptrdiff_t(cell / kColumns) * wide + cell % kColumns) * kCell * times, wide);
    }
}

}  // namespace kanji
