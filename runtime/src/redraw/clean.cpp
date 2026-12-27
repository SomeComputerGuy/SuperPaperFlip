#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <utility>

#include "pixels.h"

namespace redraw {
namespace {

constexpr float kDifferent = 18;       // colours of neighbours that belong to one area differ less
constexpr float kEdge = 9.6f;          // a texel between two others that differ from it by more is the soft edge of one
constexpr float kSameArea = 42;        // areas that differ less along their border are one
constexpr int kLeastFlat = 3, kLeastArea = 9;  // texels of an area, before and after areas were joined
constexpr int kMostMixed = 16;         // texels that a mixture has at most
constexpr float kMixed = 32;           // how near a mixture is to one of the colours around it
constexpr float kContrast = 100;       // and how far from each of them alone
constexpr int kOnGrid = 45;            // percent of its sides that lie between two blocks
constexpr float kSoft = 2.2f;          // of the borders between areas, in texels of the large drawing
constexpr int kNear = 3;               // how far from an area its colour counts
constexpr int kSpread = 8;             // how far its colour is known

float cubic(float a, float b, float c, float d, float f) { return b + 0.5f * f * (c - a + f * (2 * a - 5 * b + 4 * c - d + f * (3 * (b - c) + d - a))); }

struct Box {
    int x0, y0, x1, y1;  // x1 and y1 behind the last one
    int w() const { return x1 - x0; }
    int h() const { return y1 - y0; }
    bool has(int x, int y) const { return x >= x0 && y >= y0 && x < x1 && y < y1; }
    Box around(int by, int w, int h) const { return {std::max(x0 - by, 0), std::max(y0 - by, 0), std::min(x1 + by, w), std::min(y1 + by, h)}; }
    void take(int x, int y) { x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1); }
};
constexpr Box kEmpty{1 << 30, 1 << 30, 0, 0};

// The colours of the texels of `known` spread over the others, one texel further each time.
void spread(std::vector<Color>& colors, std::vector<uint8_t>& known, int w, int h, int times) {
    std::vector<int> edge;
    auto beside = [&](int i, auto&& each) {
        const int x = i % w, y = i / w;
        for (int v = std::max(y - 1, 0); v <= std::min(y + 1, h - 1); v++)
            for (int u = std::max(x - 1, 0); u <= std::min(x + 1, w - 1); u++) each(v * w + u);
    };
    for (int i = 0; i < w * h; i++) {
        if (known[i]) continue;
        bool at_edge = false;
        beside(i, [&](int j) { at_edge |= known[j] == 1; });
        if (at_edge) edge.push_back(i), known[i] = 2;
    }
    for (; !edge.empty() && times; times--) {
        std::vector<Color> now(edge.size());
        for (size_t n = 0; n < edge.size(); n++) {
            Color sum{};
            float count = 0;
            beside(edge[n], [&](int j) {
                if (known[j] != 1) return;
                for (int c = 0; c < 3; c++) sum[c] += colors[j][c];
                count++;
            });
            for (int c = 0; c < 3; c++) now[n][c] = sum[c] / count;
        }
        for (size_t n = 0; n < edge.size(); n++) colors[edge[n]] = now[n], known[edge[n]] = 1;
        std::vector<int> next;
        for (const int i : edge) beside(i, [&](int j) { if (!known[j]) next.push_back(j), known[j] = 2; });
        edge = std::move(next);
    }
}

// The texel x, y of a picture `times` as large. `at(x, y)` gives a color of the small one, inside of it.
template <typename At> Color enlarged(At&& at, int x, int y, int w, int h, int times = kTimes) {
    const float px = (float(x) + 0.5f) / float(times) - 0.5f, py = (float(y) + 0.5f) / float(times) - 0.5f;
    const int ix = int(std::floor(px)), iy = int(std::floor(py));
    Color out;
    for (int c = 0; c < 3; c++) {
        float r[4];
        for (int j = 0; j < 4; j++) {
            const int row = std::clamp(iy - 1 + j, 0, h - 1);
            auto of = [&](int i) { return at(std::clamp(ix - 1 + i, 0, w - 1), row)[c]; };
            r[j] = cubic(of(0), of(1), of(2), of(3), px - float(ix));
        }
        out[c] = std::clamp(cubic(r[0], r[1], r[2], r[3], py - float(iy)), 0.0f, 255.0f);
    }
    return out;
}

// The number of the area that each texel belongs to, -1: to none.
struct Areas {
    std::vector<int> of;
    std::vector<std::vector<int>> texels;
};

Areas find_areas(const Drawing& d, const std::vector<Color>& color, const std::vector<uint8_t>& drawn) {
    const int w = d.w, h = d.h;
    // a texel between two others in place and in colour is the soft edge of one of them
    auto between = [&](int p, int i, int q) {
        if (!drawn[p] || !drawn[q]) return false;
        const float a = difference(color[p], color[i]), b = difference(color[i], color[q]);
        return a > kEdge && b > kEdge && a + b < difference(color[p], color[q]) * 1.5f;
    };
    std::vector<uint8_t> flat(color.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int i = y * w + x;
            if (!drawn[i]) continue;
            const bool across = x && x + 1 < w, down = y && y + 1 < h;
            if ((across && between(i - 1, i, i + 1)) || (down && between(i - w, i, i + w)) ||
                (across && down && (between(i - w - 1, i, i + w + 1) || between(i - w + 1, i, i + w - 1)))) continue;
            int same = 0;
            for (int v = std::max(y - 1, 0); v <= std::min(y + 1, h - 1); v++)
                for (int u = std::max(x - 1, 0); u <= std::min(x + 1, w - 1); u++)
                    same += (v != y || u != x) && drawn[v * w + u] && difference(color[i], color[v * w + u]) < kDifferent;
            flat[i] = same >= 2;
        }
    Areas a{std::vector<int>(color.size(), -1), {}};
    for (int i = 0; i < w * h; i++) {
        if (!flat[i] || a.of[i] >= 0) continue;
        const int number = int(a.texels.size());
        std::vector<int> all{i};
        a.of[i] = number;
        for (size_t n = 0; n < all.size(); n++) {
            const int q = all[n], x = q % w, y = q / w;
            for (int v = std::max(y - 1, 0); v <= std::min(y + 1, h - 1); v++)
                for (int u = std::max(x - 1, 0); u <= std::min(x + 1, w - 1); u++) {
                    const int j = v * w + u;
                    if (flat[j] && a.of[j] < 0 && difference(color[q], color[j]) < kDifferent) a.of[j] = number, all.push_back(j);
                }
        }
        if (int(all.size()) < kLeastFlat) {
            for (const int j : all) a.of[j] = -2;  // seen
            all.clear();
        }
        a.texels.push_back(std::move(all));
    }
    // areas that touch, or have only a soft edge between them, and hardly differ there are one
    std::map<std::pair<int, int>, std::pair<float, int>> seams;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int i = y * w + x;
            if (a.of[i] < 0) continue;
            for (const auto& [dx, dy] : {std::pair{1, 0}, {0, 1}, {2, 0}, {0, 2}}) {
                if (x + dx >= w || y + dy >= h) continue;
                const int j = (y + dy) * w + x + dx;
                if (a.of[j] < 0 || a.of[j] == a.of[i]) continue;
                auto& s = seams[std::minmax(a.of[i], a.of[j])];
                s.first += difference(color[i], color[j]), s.second++;
            }
        }
    std::vector<int> root(a.texels.size());
    for (size_t i = 0; i < root.size(); i++) root[i] = int(i);
    auto root_of = [&](int i) {
        while (root[i] != i) i = root[i] = root[root[i]];
        return i;
    };
    for (const auto& [two, s] : seams)
        if (s.first / float(s.second) < kSameArea) root[root_of(two.first)] = root_of(two.second);
    Areas joined{std::vector<int>(color.size(), -1), {}};
    std::vector<std::vector<int>> all(root.size());
    for (int i = 0; i < w * h; i++)
        if (a.of[i] >= 0) all[root_of(a.of[i])].push_back(i);
    for (std::vector<int>& t : all) {
        if (int(t.size()) < kLeastArea) continue;
        for (const int i : t) joined.of[i] = int(joined.texels.size());
        joined.texels.push_back(std::move(t));
    }
    return joined;
}

// Whether the color can be mixed from three (or two) of `others`.
bool is_mixture(const Color& color, const std::vector<Color>& others) {
    for (const Color& a : others)
        for (const Color& b : others)
            for (const Color& c : others)
                for (int i = 0; i <= 10; i++)
                    for (int j = 0; i + j <= 10; j++) {
                        Color m;
                        for (int k = 0; k < 3; k++) m[k] = (a[k] * float(i) + b[k] * float(j) + c[k] * float(10 - i - j)) / 10;
                        if (difference(m, color) < kMixed) return true;
                    }
    return false;
}

// Takes the mixtures out of `a`; returns their texels.
std::vector<int> take_mixtures(Areas& a, const std::vector<Color>& color, int w, int h) {
    std::vector<Color> mean(a.texels.size());
    for (size_t n = 0; n < mean.size(); n++) {
        for (const int i : a.texels[n])
            for (int c = 0; c < 3; c++) mean[n][c] += color[i][c];
        for (float& c : mean[n]) c /= float(a.texels[n].size());
    }
    std::vector<int> gone;
    for (size_t n = 0; n < mean.size(); n++) {
        const std::vector<int>& texels = a.texels[n];
        if (int(texels.size()) > kMostMixed) continue;
        std::vector<int> around;
        int sides = 0, on_grid = 0;
        for (const int i : texels) {
            const int x = i % w, y = i / w;
            for (int v = std::max(y - 2, 0); v <= std::min(y + 2, h - 1); v++)
                for (int u = std::max(x - 2, 0); u <= std::min(x + 2, w - 1); u++)
                    if (const int o = a.of[v * w + u]; o >= 0 && o != int(n) && std::ranges::find(around, o) == around.end()) around.push_back(o);
            auto side = [&](int j, bool grid) { if (a.of[j] != int(n)) sides++, on_grid += grid; };
            if (x) side(i - 1, x % 4 == 0);
            if (x + 1 < w) side(i + 1, x % 4 == 3);
            if (y) side(i - w, y % 4 == 0);
            if (y + 1 < h) side(i + w, y % 4 == 3);
        }
        std::vector<Color> larger;
        bool apart = true;
        for (const int o : around) {
            if (a.texels[o].size() > texels.size()) larger.push_back(mean[o]);
            apart &= int(a.texels[o].size()) <= kMostMixed || difference(mean[n], mean[o]) > kContrast;
        }
        if (larger.size() >= 2 && apart && on_grid * 100 >= sides * kOnGrid && is_mixture(mean[n], larger)) gone.push_back(int(n));
    }
    std::vector<int> out;
    for (const int n : gone) {
        for (const int i : a.texels[n]) a.of[i] = -1;
        out.insert(out.end(), a.texels[n].begin(), a.texels[n].end());
        a.texels[n].clear();
    }
    return out;
}

// Parts of a figure were cut out of the whole one: the soft outer side of their line is a mixture with the colour that they lie on,
// which is nowhere else in them. Returns that colour, and takes its mixtures out of the inside, where the packing brought them.
std::optional<Color> find_ground(std::vector<Color>& color, const std::vector<uint8_t>& drawn, int w, int h, bool sure) {
    constexpr int kDeep = 3;          // texels from the edge that can be such mixtures
    constexpr float kLine = 110;      // a line is darker
    constexpr float kLighter = 16;    // and a mixture lighter than it by this
    constexpr float kOff = 22;        // how far a mixture may be from the straight way between both colours
    auto light = [](const Color& c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; };
    std::vector<int> depth(color.size());  // 0: not drawn or deeper, 1: at the edge
    for (int n = 1; n <= kDeep; n++)
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const int i = y * w + x;
                if (!drawn[i] || depth[i]) continue;
                auto outer = [&](int j) { return n == 1 ? !drawn[j] : depth[j] == n - 1; };
                if ((x && outer(i - 1)) || (x + 1 < w && outer(i + 1)) || (y && outer(i - w)) || (y + 1 < h && outer(i + w))) depth[i] = n;
            }
    struct Mixture {
        int at;
        Color line;
    };
    std::vector<Mixture> edge, inner;
    int edges = 0;
    for (int i = 0; i < w * h; i++) {
        if (!depth[i]) continue;
        edges += depth[i] == 1;
        const int x = i % w, y = i / w;
        // the line is beside it, or behind another mixture
        const Color* line = nullptr;
        for (int far = 1; far <= 2; far++) {
            for (int v = std::max(y - far, 0); v <= std::min(y + far, h - 1); v++)
                for (int u = std::max(x - far, 0); u <= std::min(x + far, w - 1); u++)
                    if (const int j = v * w + u; depth[j] && (!line || light(color[j]) < light(*line))) line = &color[j];
            if (light(*line) < kLine && light(color[i]) - light(*line) > kLighter) break;
        }
        if (light(*line) > kLine || light(color[i]) - light(*line) < kLighter) continue;
        (depth[i] == 1 ? edge : inner).push_back({i, *line});
    }
    if (edge.empty() || int(edge.size()) * 8 < edges) return {};
    auto mixed = [&](const Mixture& m, const Color& ground) {
        float along = 0, length = 0;
        for (int c = 0; c < 3; c++) along += (color[m.at][c] - m.line[c]) * (ground[c] - m.line[c]), length += (ground[c] - m.line[c]) * (ground[c] - m.line[c]);
        const float part = std::clamp(along / std::max(length, 1.0f), 0.0f, 1.0f);
        Color way;
        for (int c = 0; c < 3; c++) way[c] = m.line[c] + (ground[c] - m.line[c]) * part;
        return difference(way, color[m.at]) < kOff;
    };
    // the colour at the edge that explains most of the others; of those that explain about as many the farthest from the line,
    // as the others are mixtures, too
    std::vector<int> explained;
    for (const Mixture& g : edge) {
        const Color c = color[g.at];
        explained.push_back(int(std::ranges::count_if(edge, [&](const Mixture& m) { return mixed(m, c); })));
    }
    const int most = *std::ranges::max_element(explained);
    Color ground{};
    float farthest = 0;
    for (size_t i = 0; i < edge.size(); i++)
        if (const float far = difference(color[edge[i].at], edge[i].line); explained[i] * 10 >= most * 9 && far > farthest) farthest = far, ground = color[edge[i].at];
    if (most * 2 < int(edge.size())) return {};
    // it must be rare in what lies behind the edge, and deep inside, if there is such a place
    int all[2]{}, like[2]{};
    for (int i = 0; i < w * h; i++) {
        if (!drawn[i] || depth[i] == 1) continue;
        const bool deep = !depth[i], is = difference(color[i], ground) < kOff;
        all[0]++, like[0] += is, all[1] += deep, like[1] += deep && is;
    }
    if ((like[0] * 20 > all[0] && !sure) || like[1] * 20 > all[1]) return {};
    std::vector<uint8_t> soft(color.size());
    for (const Mixture& m : edge) soft[m.at] = 1;
    for (const Mixture& m : inner) {
        const int x = m.at % w, y = m.at / w;
        const bool behind = (x && soft[m.at - 1]) || (x + 1 < w && soft[m.at + 1]) || (y && soft[m.at - w]) || (y + 1 < h && soft[m.at + w]);
        if (!behind && mixed(m, ground)) color[m.at] = m.line;
    }
    return ground;
}

// What one area looks like around the mixtures, in texels of the large drawing.
struct Patch {
    Box box;  // of the small drawing
    std::vector<Color> color;
    std::vector<uint8_t> near;  // small texels

    const Color& at(int x, int y) const { return color[size_t(y - box.y0 * kTimes) * size_t(box.w() * kTimes) + size_t(x - box.x0 * kTimes)]; }
};

}  // namespace

float difference(const Color& a, const Color& b) {
    const float r = a[0] - b[0], g = a[1] - b[1], u = a[2] - b[2];
    return std::sqrt(0.6f * r * r + 1.4f * g * g + u * u);
}

Color enlarged(const std::vector<Color>& from, int w, int h, int times, int x, int y) {
    return enlarged([&](int u, int v) -> const Color& { return from[size_t(v) * w + u]; }, x, y, w, h, times);
}

std::vector<Color> cleaned(const Drawing& d, bool on_ground) {
    const int w = d.w, h = d.h;
    std::vector<Color> color(d.texels.size());
    std::vector<uint8_t> drawn(d.texels.size());
    for (size_t i = 0; i < color.size(); i++) {
        for (int c = 0; c < 3; c++) color[i][c] = float(d.texels[i] >> 8 * c & 255);
        drawn[i] = d.texels[i] >> 31;
    }
    const std::optional<Color> ground = find_ground(color, drawn, w, h, on_ground);
    Areas areas = find_areas(d, color, drawn);
    const std::vector<int> mixtures = take_mixtures(areas, color, w, h);
    std::vector<Color> out = color;
    {
        std::vector<uint8_t> known = drawn;
        spread(out, known, w, h, w + h);
        for (size_t i = 0; ground && i < out.size(); i++)
            if (!drawn[i]) out[i] = *ground;
    }
    if (mixtures.empty()) return out;

    std::vector<uint8_t> trust(color.size(), 1), wanted(color.size());
    for (const int i : mixtures) trust[i] = 0;
    // the borders between areas are softened over kReach large texels
    constexpr int kReach = int(kSoft * 3), kMargin = (kReach + kTimes - 1) / kTimes;
    for (const int i : mixtures)
        for (int v = std::max(i / w - kMargin, 0); v <= std::min(i / w + kMargin, h - 1); v++)
            for (int u = std::max(i % w - kMargin, 0); u <= std::min(i % w + kMargin, w - 1); u++) wanted[v * w + u] = 1;

    const int wide = w * kTimes, high = h * kTimes;
    std::vector<Patch> patches;
    for (const std::vector<int>& texels : areas.texels) {
        Box box = kEmpty;
        std::vector<uint8_t> near(texels.empty() ? 0 : color.size());
        for (const int i : texels)
            for (int v = std::max(i / w - kNear, 0); v <= std::min(i / w + kNear, h - 1); v++)
                for (int u = std::max(i % w - kNear, 0); u <= std::min(i % w + kNear, w - 1); u++) {
                    near[v * w + u] = 1;
                    if (wanted[v * w + u]) box.take(u, v);
                }
        if (box.x0 >= box.x1) continue;
        const int own = areas.of[texels[0]];
        Patch p{box.around(kMargin, w, h), {}, {}};
        const Box from = p.box.around(kSpread + 2, w, h);
        std::vector<Color> some(size_t(from.w()) * from.h());
        std::vector<uint8_t> known(some.size());
        for (int y = 0; y < from.h(); y++)
            for (int x = 0; x < from.w(); x++) {
                const int i = (from.y0 + y) * w + from.x0 + x;
                some[y * from.w() + x] = out[i], known[y * from.w() + x] = areas.of[i] == own;
            }
        spread(some, known, from.w(), from.h(), kSpread + kMargin);
        for (int y = p.box.y0 * kTimes; y < p.box.y1 * kTimes; y++)
            for (int x = p.box.x0 * kTimes; x < p.box.x1 * kTimes; x++)
                p.color.push_back(enlarged([&](int u, int v) -> const Color& { return some[std::clamp(v - from.y0, 0, from.h() - 1) * from.w() + std::clamp(u - from.x0, 0, from.w() - 1)]; }, x, y, w, h));
        p.near = std::move(near);
        patches.push_back(std::move(p));
    }
    // each large texel belongs to the area near it whose colour there is nearest
    std::map<int, int> labels;  // large texels around the mixtures, by place
    for (int i = 0; i < w * h; i++) {
        if (!wanted[i]) continue;
        const int sx = i % w, sy = i / w;
        for (int y = sy * kTimes; y < (sy + 1) * kTimes; y++)
            for (int x = sx * kTimes; x < (sx + 1) * kTimes; x++) {
                const Color here = enlarged([&](int u, int v) -> const Color& { return out[v * w + u]; }, x, y, w, h);
                float best = 1e9f;
                int label = -1;
                for (size_t n = 0; n < patches.size(); n++) {
                    if (!patches[n].box.has(sx, sy) || !patches[n].near[i]) continue;
                    if (const float far = difference(here, patches[n].at(x, y)); far < best) best = far, label = int(n);
                }
                labels[y * wide + x] = label;
            }
    }
    float weight[2 * kReach + 1];
    for (int i = -kReach; i <= kReach; i++) weight[i + kReach] = std::exp(-float(i * i) / (2 * kSoft * kSoft));
    const std::vector<Color> before = out;
    for (const int i : mixtures) {
        const int sx = i % w, sy = i / w;
        Color sum{};
        float count = 0;
        for (int y = sy * kTimes; y < (sy + 1) * kTimes; y++)
            for (int x = sx * kTimes; x < (sx + 1) * kTimes; x++) {
                std::vector<float> votes(patches.size());
                for (int v = -kReach; v <= kReach; v++)
                    for (int u = -kReach; u <= kReach; u++) {
                        const int lx = std::clamp(x + u, 0, wide - 1), ly = std::clamp(y + v, 0, high - 1);
                        if (!trust[ly / kTimes * w + lx / kTimes]) continue;
                        if (const int label = labels[ly * wide + lx]; label >= 0) votes[label] += weight[u + kReach] * weight[v + kReach];
                    }
                const auto most = std::ranges::max_element(votes);
                if (most == votes.end() || *most <= 0) continue;
                const Patch& p = patches[size_t(most - votes.begin())];
                if (!p.box.has(sx, sy)) continue;
                for (int c = 0; c < 3; c++) sum[c] += p.at(x, y)[c];
                count++;
            }
        if (!count) continue;
        for (float& c : sum) c /= count;
        if (difference(sum, before[i]) >= 25) out[i] = sum;
    }
    return out;
}

void correct_colors(std::vector<Color>& large, const std::vector<Color>& original, const Drawing& d) {
    constexpr float kFlat = 24;  // a larger difference is a line that became sharper, not a colour that is wrong
    constexpr float kWide = 1.2f;
    constexpr int kReach = 5;
    const int w = d.w, h = d.h, wide = w * kTimes;
    // how wrong each texel is, and how much that counts
    std::vector<std::array<float, 4>> wrong(original.size()), rows(wrong.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int i = y * w + x;
            if (!(d.texels[i] >> 31)) continue;
            Color mean{};
            for (int v = 0; v < kTimes; v++)
                for (int u = 0; u < kTimes; u++)
                    for (int c = 0; c < 3; c++) mean[c] += large[size_t(y * kTimes + v) * wide + x * kTimes + u][c] / (kTimes * kTimes);
            float most = 0;
            for (int c = 0; c < 3; c++) wrong[i][c] = original[i][c] - mean[c], most = std::max(most, std::abs(wrong[i][c]));
            const float counts = std::exp(-(most / kFlat) * (most / kFlat));
            for (int c = 0; c < 3; c++) wrong[i][c] *= counts;
            wrong[i][3] = counts;
        }
    float weight[2 * kReach + 1], all = 0;
    for (int i = -kReach; i <= kReach; i++) all += weight[i + kReach] = std::exp(-float(i * i) / (2 * kWide * kWide));
    for (float& v : weight) v /= all;
    auto soften = [&](const std::vector<std::array<float, 4>>& from, std::vector<std::array<float, 4>>& to, bool across) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                std::array<float, 4> sum{};
                for (int k = -kReach; k <= kReach; k++) {
                    const std::array<float, 4>& f = across ? from[y * w + std::clamp(x + k, 0, w - 1)] : from[std::clamp(y + k, 0, h - 1) * w + x];
                    for (int c = 0; c < 4; c++) sum[c] += f[c] * weight[k + kReach];
                }
                to[y * w + x] = sum;
            }
    };
    soften(wrong, rows, true), soften(rows, wrong, false);
    for (std::array<float, 4>& t : wrong)
        for (int c = 0; c < 3; c++) t[c] /= t[3] + 1e-3f;
    for (int y = 0; y < h * kTimes; y++)
        for (int x = 0; x < wide; x++) {
            const float px = (float(x) + 0.5f) / kTimes - 0.5f, py = (float(y) + 0.5f) / kTimes - 0.5f;
            const int x0 = int(std::floor(px)), y0 = int(std::floor(py));
            const float right = px - float(x0), down = py - float(y0);
            auto at = [&](int u, int v) -> const std::array<float, 4>& { return wrong[std::clamp(v, 0, h - 1) * w + std::clamp(u, 0, w - 1)]; };
            Color& to = large[size_t(y) * wide + x];
            for (int c = 0; c < 3; c++)
                to[c] = std::clamp(to[c] + (at(x0, y0)[c] * (1 - right) + at(x0 + 1, y0)[c] * right) * (1 - down) + (at(x0, y0 + 1)[c] * (1 - right) + at(x0 + 1, y0 + 1)[c] * right) * down, 0.0f, 255.0f);
        }
}

}  // namespace redraw
