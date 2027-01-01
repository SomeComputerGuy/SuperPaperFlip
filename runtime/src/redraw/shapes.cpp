#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "fit.h"

namespace redraw {
namespace {

constexpr float kSame = 14;       // texels of one colour differ less from it
constexpr float kOff = 20;        // a mixture of two colours is not farther from the straight way between them
constexpr size_t kMost = 7;       // colours of such a drawing
constexpr float kShade = 40;
constexpr int kOthers = 20;       // one texel in so many may be something else
constexpr float kFlat = 3;        // in a drawing of boxes a colour differs less from itself

Color mixture(const Color& a, const Color& b, float part) {
    Color c;
    for (int k = 0; k < 3; k++) c[k] = a[k] + (b[k] - a[k]) * part;
    return c;
}

// the mixture of `a` and `b` nearest to `c`: how much of `b` it has
float part_of(const Color& c, const Color& a, const Color& b) {
    float along = 0, length = 0;
    for (int k = 0; k < 3; k++) along += (c[k] - a[k]) * (b[k] - a[k]), length += (b[k] - a[k]) * (b[k] - a[k]);
    return length > 0 ? std::clamp(along / length, 0.0f, 1.0f) : 0;
}

// how far `c` is from the nearest mixture of two of `colors`
float from_mixtures(const Color& c, const std::vector<Color>& colors) {
    float best = 1e9f;
    for (size_t i = 0; i < colors.size(); i++)
        for (size_t j = i; j < colors.size(); j++) {
            const Color &a = colors[i], &b = colors[j];
            best = std::min(best, difference(mixture(a, b, part_of(c, a, b)), c));
        }
    return best;
}

// the marked texels that lie together with this one; their marks go
std::vector<int> together(std::vector<uint8_t>& marked, int w, int h, int first) {
    std::vector<int> all{first};
    marked[size_t(first)] = 0;
    for (size_t n = 0; n < all.size(); n++)
        for (int v = std::max(all[n] / w - 1, 0); v <= std::min(all[n] / w + 1, h - 1); v++)
            for (int u = std::max(all[n] % w - 1, 0); u <= std::min(all[n] % w + 1, w - 1); u++)
                if (std::exchange(marked[size_t(v) * w + u], 0)) all.push_back(v * w + u);
    return all;
}

// how many of the marked texels lie together at most
int most_together(std::vector<uint8_t> marked, int w, int h) {
    size_t most = 0;
    for (int first = 0; first < w * h; first++)
        if (marked[size_t(first)]) most = std::max(most, together(marked, w, h, first).size());
    return int(most);
}

constexpr float kPlain = 25;

// as large as the drawing
std::vector<Color> from_afar(const Drawing& d, const std::vector<Color>& made) {
    std::vector<Color> small(d.texels.size());
    for (size_t i = 0; i < made.size(); i++) {
        const size_t wide = size_t(d.w) * kTimes, at = i / wide / kTimes * d.w + i % wide / kTimes;
        for (int k = 0; k < 3; k++) small[at][k] += made[i][k] / (kTimes * kTimes);
    }
    return small;
}

// how far a colour is from all between those in and around a texel
float off_from(const Color& c, const std::vector<Color>& in, const Drawing& d, int x, int y, int around) {
    Color low = in[size_t(y) * d.w + x], high = low, nearest;
    for (int v = std::max(y - around, 0); v <= std::min(y + around, d.h - 1); v++)
        for (int u = std::max(x - around, 0); u <= std::min(x + around, d.w - 1); u++)
            for (int k = 0; k < 3; k++) {
                low[k] = std::min(low[k], in[size_t(v) * d.w + u][k]);
                high[k] = std::max(high[k], in[size_t(v) * d.w + u][k]);
            }
    for (int k = 0; k < 3; k++) nearest[k] = std::clamp(c[k], low[k], high[k]);
    return difference(nearest, c);
}

// The largest part inside of the figure, in texels, that is missing in `small` or that the drawing doesn't have. At the figure's rim the
// line may be a little thinner.
int wrong_part(const Drawing& d, const std::vector<Color>& cleaned, const std::vector<uint8_t>& whole, const std::vector<Color>& small) {
    constexpr int kRim = 2;
    auto inside = [&](int x, int y) {
        for (int v = std::max(y - kRim, 0); v <= std::min(y + kRim, d.h - 1); v++)
            for (int u = std::max(x - kRim, 0); u <= std::min(x + kRim, d.w - 1); u++)
                if (!(d.texels[size_t(v) * d.w + u] >> 31)) return false;
        return true;
    };
    std::vector<uint8_t> missing(cleaned.size()), invented(cleaned.size());
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++) {
            const size_t i = size_t(y) * d.w + x;
            missing[i] = off_from(cleaned[i], small, d, x, y, whole[i] ? 0 : 1) > kPlain && inside(x, y);
            invented[i] = off_from(small[i], cleaned, d, x, y, 1) > kPlain && inside(x, y);
        }
    return std::max(most_together(std::move(missing), d.w, d.h), most_together(std::move(invented), d.w, d.h));
}

// `made` seen from as far as the drawing is the drawing: flat places have their colour, and a texel at an edge lies between the
// colours around it, as the edge may move a little. One texel in `few` may differ, one in `very_few` plainly: faults of the packing. Many
// that lie together are a part that is wrong; for that alone `network`, the picture there would be instead, is only better if it isn't
// plainly farther from the drawing as a whole.
bool same_picture(const Drawing& d, const std::vector<Color>& colors, const std::vector<Color>& cleaned, const std::vector<uint8_t>& whole, const std::vector<Color>& made, const std::vector<Color>& network, int few, int very_few) {
    constexpr float kSeen = 7, kMissing = 14, kMixed = 19, kExact = 0.1f;
    constexpr int kPart = 10;
    const std::vector<Color> small = from_afar(d, made);
    int all = 0, seen = 0, plain = 0;
    std::vector<uint8_t> wrong(cleaned.size());
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++) {
            const size_t i = size_t(y) * d.w + x;
            if (!(d.texels[i] >> 31)) continue;
            const float off = off_from(cleaned[i], small, d, x, y, whole[i] ? 0 : 1);
            all++, seen += off > kSeen, plain += off > kPlain;
            // the packing leaves exact mixtures of two flat colours beside edges, which nobody drew: less is asked of them than of a shade
            wrong[i] = off > kMissing && (off > kMixed || from_mixtures(cleaned[i], colors) > kExact);
            // four alike beside each other are a detail that is missing
            if (x && y && std::ranges::all_of(std::array{i, i - 1, i - d.w, i - d.w - 1}, [&](size_t j) { return wrong[j] && difference(cleaned[j], cleaned[i]) < kSame / 2; })) return false;
        }
    if (seen * few >= all || plain * very_few >= all) return false;
    if (wrong_part(d, cleaned, whole, small) <= kPart) return true;
    const std::vector<Color> other = from_afar(d, network);
    float far = 0, others = 0;
    for (size_t i = 0; i < small.size(); i++)
        if (d.texels[i] >> 31) far += difference(small[i], cleaned[i]), others += difference(other[i], cleaned[i]);
    return others > 1.5f * far;
}

// Whether the edge has what is drawn in it, and nothing else: only texels beside the edge may differ.
bool same_edge(const Drawing& d, const std::vector<uint8_t>& edge) {
    constexpr float kOther = 0.7f;
    std::vector<float> small(d.texels.size());
    for (size_t i = 0; i < edge.size(); i++) {
        const size_t wide = size_t(d.w) * kTimes;
        small[i / wide / kTimes * d.w + i % wide / kTimes] += edge[i] / 255.0f / (kTimes * kTimes);
    }
    int all = 0, wrong = 0;
    for (size_t i = 0; i < small.size(); i++) {
        const bool on = d.texels[i] >> 31;
        all += on, wrong += std::abs(small[i] - float(on)) > kOther;
    }
    return wrong * 40 < all + 40;
}

// Where boxes meet in a block of 4 x 4 texels, the packing left spots in it, mixtures of the colours around them; a block of two
// colours is exact. Each texel of one gets the colour that is next to the spot on most sides. Empty: there are none, there are too
// many, or the sides don't tell.
std::vector<Color> without_spots(const Drawing& d, const std::vector<Color>& cleaned) {
    constexpr int kBlock = 4, kLargest = 9, kSpots = 25;  // texels of a spot in a block, one of so many of all: at most
    constexpr float kMixed = 6;
    std::vector<uint8_t> spot(cleaned.size());
    auto drawn = [&](int x, int y) { return x >= 0 && y >= 0 && x < d.w && y < d.h && d.texels[size_t(y) * d.w + x] >> 31; };
    auto color = [&](int x, int y) -> const Color& { return cleaned[size_t(y) * d.w + x]; };
    for (int by = 0; by + kBlock <= d.h; by += kBlock)
        for (int bx = 0; bx + kBlock <= d.w; bx += kBlock) {
            std::vector<Color> colors;
            bool whole = true;
            for (int i = 0; i < kBlock * kBlock && whole; i++) {
                const int x = bx + i % kBlock, y = by + i / kBlock;
                whole = drawn(x, y);
                if (whole && std::ranges::none_of(colors, [&](const Color& c) { return difference(c, color(x, y)) < kFlat; })) colors.push_back(color(x, y));
            }
            if (!whole || colors.size() < 3) continue;
            uint32_t done = 0;
            for (int first = 0; first < kBlock * kBlock; first++) {
                if (done >> first & 1) continue;
                done |= 1u << first;
                std::vector<int> area{first};
                std::vector<Color> around;
                const Color& here = color(bx + first % kBlock, by + first / kBlock);
                for (size_t n = 0; n < area.size(); n++)
                    for (int v = -1; v <= 1; v++)
                        for (int u = -1; u <= 1; u++) {
                            const int x = area[n] % kBlock + u, y = area[n] / kBlock + v;
                            if (!drawn(bx + x, by + y)) continue;
                            if (difference(here, color(bx + x, by + y)) >= kFlat) around.push_back(color(bx + x, by + y));
                            else if (const int i = y * kBlock + x; (!u || !v) && x >= 0 && y >= 0 && x < kBlock && y < kBlock && !(done >> i & 1)) done |= 1u << i, area.push_back(i);
                        }
                if (area.size() > kLargest || around.size() < 2 || from_mixtures(here, around) >= kMixed) continue;
                for (const int i : area) spot[size_t(by + i / kBlock) * d.w + bx + i % kBlock] = 1;
            }
        }
    // what goes on beside it with the same colour is something drawn
    std::vector<int> drawing;
    for (int i = 0; i < int(spot.size()); i++)
        if (!spot[size_t(i)]) drawing.push_back(i);
    for (size_t n = 0; n < drawing.size(); n++) {
        const int x = drawing[n] % d.w, y = drawing[n] / d.w;
        for (const auto& [u, v] : {std::pair{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}})
            if (drawn(u, v) && spot[size_t(v) * d.w + u] && difference(color(x, y), color(u, v)) < kFlat) spot[size_t(v) * d.w + u] = 0, drawing.push_back(v * d.w + u);
    }
    // and so is what is longer than a block, as a line of a shade
    std::vector<uint8_t> seen(spot.size());
    for (int first = 0; first < int(spot.size()); first++) {
        if (!spot[size_t(first)] || seen[size_t(first)]) continue;
        seen[size_t(first)] = 1;
        std::vector<int> area{first};
        int left = d.w, right = 0, top = d.h, bottom = 0;
        for (size_t n = 0; n < area.size(); n++) {
            const int x = area[n] % d.w, y = area[n] / d.w;
            left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
            for (const auto& [u, v] : {std::pair{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}})
                if (const int i = v * d.w + u; drawn(u, v) && spot[size_t(i)] && !seen[size_t(i)] && difference(color(x, y), color(u, v)) < kFlat) seen[size_t(i)] = 1, area.push_back(i);
        }
        if (std::max(right - left, bottom - top) >= kBlock)
            for (const int i : area) spot[size_t(i)] = 0;
    }
    const auto spots = std::ranges::count(spot, 1);
    if (!spots || spots * kSpots > int(cleaned.size())) return {};
    std::vector<Color> now = cleaned;
    std::vector<std::vector<Color>> open(cleaned.size());  // what a texel may be of which the sides say several, those of most first
    for (size_t i = 0; i < cleaned.size(); i++) {
        if (!spot[i]) continue;
        std::vector<Color> sides;
        for (const auto& [a, b] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) {
            int x = int(i) % d.w + a, y = int(i) / d.w + b;
            while (x >= 0 && y >= 0 && x < d.w && y < d.h && spot[size_t(y) * d.w + x]) x += a, y += b;
            if (x >= 0 && y >= 0 && x < d.w && y < d.h && d.texels[size_t(y) * d.w + x] >> 31) sides.push_back(cleaned[size_t(y) * d.w + x]);
        }
        auto agree = [&](const Color& c) { return std::ranges::count_if(sides, [&](const Color& o) { return difference(c, o) < kFlat; }); };
        if (sides.empty()) return {};
        std::ranges::stable_sort(sides, std::greater{}, agree);
        std::vector<Color> either;
        for (const Color& c : sides)
            if (std::ranges::none_of(either, [&](const Color& o) { return difference(c, o) < kFlat; })) either.push_back(c);
        now[i] = either[0];
        if (either.size() > 1) open[i] = std::move(either);
    }
    // those get the colour with which the edges have fewer corners, all of a spot together. If that says nothing: with which fewer of them
    // are a box's own, and not an edge that ends at another box
    auto corners = [&](const std::vector<int>& area) {
        std::vector<int> places;  // of 2 x 2 texels
        for (const int i : area)
            for (const int at : {i - d.w - 1, i - d.w, i - 1, i})
                if (at >= 0 && at / d.w + 1 < d.h && at % d.w + 1 < d.w) places.push_back(at);
        std::ranges::sort(places);
        places.erase(std::ranges::unique(places).begin(), places.end());
        std::pair<int, int> count;
        for (const int i : places) {
            auto same = [&](int a, int b) { return difference(now[size_t(i + a)], now[size_t(i + b)]) < kFlat; };
            const int sides = same(0, 1) + same(d.w, d.w + 1) + same(0, d.w) + same(1, d.w + 1);
            if ((same(0, 1) && same(d.w, d.w + 1)) || (same(0, d.w) && same(1, d.w + 1))) continue;
            count.first++, count.second += sides == 2;
        }
        return count;
    };
    for (size_t first = 0; first < open.size(); first++) {
        if (open[first].empty()) continue;
        const std::vector<Color> either = std::move(open[first]);
        open[first].clear();
        std::vector<int> area{int(first)};
        for (size_t n = 0; n < area.size(); n++) {
            const int x = area[n] % d.w, y = area[n] / d.w;
            for (const auto& [u, v] : {std::pair{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}}) {
                if (u < 0 || v < 0 || u >= d.w || v >= d.h) continue;
                std::vector<Color>& there = open[size_t(v) * d.w + u];
                if (there.empty() || !std::ranges::all_of(there, [&](const Color& c) { return std::ranges::any_of(either, [&](const Color& o) { return difference(c, o) < kFlat; }); })) continue;
                there.clear(), area.push_back(v * d.w + u);
            }
        }
        // at the rim of the drawing nothing may tell, and either is as good
        const bool at_rim = std::ranges::any_of(area, [&](int i) { return i % d.w == 0 || i % d.w == d.w - 1 || i / d.w == 0 || i / d.w == d.h - 1; });
        std::vector<std::pair<int, int>> counts;
        auto fill = [&](const Color& c) { for (const int i : area) now[size_t(i)] = c; };
        for (const Color& c : either) fill(c), counts.push_back(corners(area));
        const auto best = std::ranges::min_element(counts);
        if (std::ranges::count(counts, *best) > 1 && !at_rim) return {};
        fill(either[size_t(best - counts.begin())]);
    }
    return now;
}

// A drawing of nothing but boxes: tiles, stripes, figures of the old games. All its edges are straight for some texels, which those of
// round and slanted shapes are not. The boxes stay what they are.
bool draw_boxes(const Drawing& d, const std::vector<Color>& cleaned, std::vector<Color>& large, std::vector<uint8_t>& edge) {
    constexpr int kShortest = 3;
    constexpr float kStep = 9.5f;
    auto differ = [&](size_t a, size_t b) {
        const bool on = d.texels[a] >> 31;
        return on != bool(d.texels[b] >> 31) || (on && difference(cleaned[a], cleaned[b]) >= kFlat);
    };
    int edges = 0, steps = 0;  // steps: from a colour to the next one that 16 bits have, as in a shade
    // `next`: the step across the edges, `along`: the one along them
    auto straight = [&](int across, int length, size_t next, size_t along) {
        for (int n = 0; n + 1 < across; n++)
            for (int k = 0, run = 0; k <= length; k++) {
                const size_t i = n * next + k * along;
                if (k < length && differ(i, i + next)) {
                    run++, edges++;
                    steps += d.texels[i] >> 31 && d.texels[i + next] >> 31 && std::ranges::all_of(std::array{0, 1, 2}, [&](int c) { return std::abs(cleaned[i][c] - cleaned[i + next][c]) < kStep; });
                    // one texel between two others that is a mixture of them is a soft edge
                    if (const size_t after = i + 2 * next; n + 2 < across && differ(i + next, after) && d.texels[i] >> 31 && d.texels[i + next] >> 31 && d.texels[after] >> 31 &&
                        difference(mixture(cleaned[i], cleaned[after], part_of(cleaned[i + next], cleaned[i], cleaned[after])), cleaned[i + next]) < kFlat) return false;
                    continue;
                }
                if (run && run < kShortest && k < length && k > run) return false;
                run = 0;
            }
        return true;
    };
    if (!straight(d.w, d.h, 1, size_t(d.w)) || !straight(d.h, d.w, size_t(d.w), 1) || steps * 2 > edges) return false;
    edge.resize(large.size());
    for (size_t i = 0; i < large.size(); i++) {
        const size_t wide = size_t(d.w) * kTimes, at = i / wide / kTimes * d.w + i % wide / kTimes;
        large[i] = cleaned[at], edge[i] = d.texels[at] >> 31 ? 255 : 0;
    }
    return true;
}

}  // namespace

bool draw_shapes(const Drawing& d, const std::vector<Color>& cleaned, std::vector<Color>& large, std::vector<uint8_t>& edge, bool look_further) {
    constexpr int kFiner = kTimes;
    const int far_most = look_further ? 4 : 2;
    const int w = d.w, h = d.h;
    std::vector<int> drawn;
    for (int i = 0; i < w * h; i++)
        if (d.texels[i] >> 31) drawn.push_back(i);
    if (drawn.empty()) return false;
    if (draw_boxes(d, cleaned, large, edge)) return true;
    if (const std::vector<Color> whole = without_spots(d, cleaned); !whole.empty() && draw_boxes(d, whole, large, edge)) return true;
    // its colours: each time the one that most of the texels have which the others don't explain. A colour fills whole places:
    // a texel counts for as much as there are like it beside it
    std::vector<Color> colors;
    std::vector<int> open = drawn;
    std::vector<uint8_t> whole(cleaned.size());  // all texels around it have the same colour
    for (const int i : drawn) {
        const int x = i % w, y = i / w;
        whole[size_t(i)] = 1;
        for (int v = std::max(y - 1, 0); v <= std::min(y + 1, h - 1); v++)
            for (int u = std::max(x - 1, 0); u <= std::min(x + 1, w - 1); u++)
                if (!(d.texels[size_t(v) * w + u] >> 31) || difference(cleaned[size_t(v) * w + u], cleaned[size_t(i)]) >= kSame / 2) whole[size_t(i)] = 0;
    }
    // a place of its own, however small, is a detail to keep
    auto place_left = [&] {
        std::vector<uint8_t> left(cleaned.size());
        for (const int i : open) left[size_t(i)] = 1;
        return std::ranges::any_of(open, [&](int i) {
            if (i % w + 1 == w || i / w + 1 == h) return false;
            return std::ranges::all_of(std::array{i + 1, i + w, i + w + 1}, [&](int j) { return left[size_t(j)] && difference(cleaned[size_t(j)], cleaned[size_t(i)]) < kSame / 2; });
        });
    };
    while (int(open.size()) * kOthers > int(drawn.size()) || place_left()) {
        if (colors.size() == kMost) return false;
        std::vector<std::pair<Color, float>> groups;
        for (const int i : open) {
            float like = 0;
            const int x = i % w, y = i / w;
            for (const auto& [u, v] : {std::pair{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}})
                like += u >= 0 && v >= 0 && u < w && v < h && difference(cleaned[size_t(v) * w + u], cleaned[i]) < kSame / 2;
            auto g = std::ranges::find_if(groups, [&](const auto& other) { return difference(other.first, cleaned[i]) < kSame; });
            if (g == groups.end()) {
                if (groups.size() > 200) return false;
                g = groups.insert(groups.end(), {cleaned[i], 0});
            }
            g->second += like * like;
        }
        const auto most = std::ranges::max_element(groups, {}, &std::pair<Color, float>::second);
        if (most->second < 8) return false;
        colors.push_back(most->first);
        std::erase_if(open, [&](int i) {
            return whole[size_t(i)] ? std::ranges::any_of(colors, [&](const Color& c) { return difference(cleaned[i], c) < kSame; })
                                    : from_mixtures(cleaned[i], colors) < kOff;
        });
    }
    // where each is pure; its mean; those that are only a soft edge between two others are none
    std::vector<int> pure(cleaned.size(), -1);
    std::vector<int> count(colors.size());
    for (int round = 0; round < 2; round++) {
        std::vector<std::array<double, 3>> sum(colors.size());
        std::ranges::fill(count, 0);
        for (size_t i = 0; i < cleaned.size(); i++) {
            pure[i] = -1;
            for (size_t c = 0; c < colors.size(); c++)
                if (difference(cleaned[i], colors[c]) < kSame && (pure[i] < 0 || difference(cleaned[i], colors[c]) < difference(cleaned[i], colors[size_t(pure[i])]))) pure[i] = int(c);
            if (pure[i] < 0) continue;
            count[size_t(pure[i])]++;
            for (int k = 0; k < 3; k++) sum[size_t(pure[i])][k] += cleaned[i][k];
        }
        for (size_t c = 0; c < colors.size(); c++)
            for (int k = 0; k < 3 && count[c]; k++) colors[c][k] = float(sum[c][k] / count[c]);
    }
    int flat = 0;
    for (const int i : drawn) flat += pure[i] >= 0;
    if (flat * 2 < int(drawn.size())) return false;  // most of it is no colour of its own: shades
    // two that are nearly the same and lie side by side are a shade, which stays one
    std::vector<int> beside(colors.size() * colors.size());
    for (int y = 0; y + 1 < h; y++)
        for (int x = 0; x + 1 < w; x++)
            for (const size_t next : {size_t(1), size_t(w)}) {
                const size_t i = size_t(y) * w + x;
                if (d.texels[i] >> 31 && d.texels[i + next] >> 31 && pure[i] >= 0 && pure[i + next] >= 0 && pure[i] != pure[i + next]) beside[size_t(std::min(pure[i], pure[i + next])) * colors.size() + size_t(std::max(pure[i], pure[i + next]))]++;
            }
    for (size_t a = 0; a < colors.size(); a++)
        for (size_t b = a + 1; b < colors.size(); b++)
            if (beside[a * colors.size() + b] > 5 && difference(colors[a], colors[b]) < kShade) {
                std::vector<uint8_t> all(cleaned.size());
                for (const int i : drawn) all[size_t(i)] = 1;
                edge = simple_edge(all, w, h);
                if (!edge.empty() && !same_edge(d, edge)) edge.clear();
                return false;
            }
    // each place belongs to the colour near it that it is most like
    const int wide = w * kFiner, high = h * kFiner;
    std::vector<int> of(size_t(wide) * high);
    for (int i = 0; i < w * h; i++) {
        const int sx = i % w, sy = i / w;
        uint32_t near = 0;
        for (int far = 1; far <= 3 && !(near & (near - 1)); far++)
            for (int v = std::max(sy - far, 0); v <= std::min(sy + far, h - 1); v++)
                for (int u = std::max(sx - far, 0); u <= std::min(sx + far, w - 1); u++)
                    if (const int p = pure[size_t(v) * w + u]; p >= 0) near |= 1u << p;
        for (int k = 0; k < kFiner * kFiner; k++) {
            const size_t at = size_t(sy * kFiner + k / kFiner) * wide + sx * kFiner + k % kFiner;
            float least = 1e9f;
            for (size_t c = 0; c < colors.size(); c++)
                if (!near || near >> c & 1)
                    if (const float far = difference(large[at], colors[c]); far < least) least = far, of[at] = int(c);
        }
    }
    // from the outermost to the innermost; each shape goes on below those that follow, so that no gap is left between them
    std::vector<float> deep(colors.size()), texels(colors.size());
    std::vector<int> depth(cleaned.size());
    for (const int i : drawn) depth[i] = 1 << 20;
    auto step = [&](int i, int j) { depth[i] = std::min(depth[i], depth[j] + 1); };
    for (int i = 0; i < w * h; i++) {
        if (i % w) step(i, i - 1);
        if (i >= w) step(i, i - w);
    }
    for (int i = w * h - 1; i >= 0; i--) {
        if (i % w + 1 < w) step(i, i + 1);
        if (i + w < w * h) step(i, i + w);
    }
    for (const int i : drawn)
        if (pure[i] >= 0) deep[size_t(pure[i])] += float(depth[i]), texels[size_t(pure[i])]++;
    std::vector<int> order;
    for (size_t c = 0; c < colors.size(); c++) order.push_back(int(c));
    std::ranges::sort(order, {}, [&](int c) { return texels[size_t(c)] ? deep[size_t(c)] / texels[size_t(c)] : 0; });
    std::vector<int> place(colors.size());
    for (size_t n = 0; n < order.size(); n++) place[size_t(order[n])] = int(n);
    auto paint = [&](std::vector<Color>& to, const std::vector<uint8_t>& cover, int color) {
        for (size_t i = 0; i < cover.size(); i++)
            for (int k = 0; k < 3 && cover[i]; k++) to[i][k] += (colors[size_t(color)][k] - to[i][k]) * float(cover[i]) / 255;
    };
    const Trace trace = [&](int n, const std::function<bool(int, int)>& part) {
        return outline(w, h, kFiner, [&](int x, int y) { return place[size_t(of[size_t(y) * wide + x])] >= n && part(x / kFiner, y / kFiner); });
    };
    // the simple shapes in it as what they are
    FlatDrawing flat_drawing{w, h, {}, std::vector(colors.size(), std::vector<float>(cleaned.size())), std::vector<uint8_t>(cleaned.size())};
    for (const int c : order) flat_drawing.colors.push_back(colors[size_t(c)]);
    std::ranges::fill(flat_drawing.shares[0], 1.0f);
    for (const int i : drawn) {
        flat_drawing.drawn[size_t(i)] = 1;
        flat_drawing.shares[0][size_t(i)] = 0;
        if (pure[i] >= 0) {
            flat_drawing.shares[size_t(place[size_t(pure[i])])][size_t(i)] = 1;
            continue;
        }
        // an edge: how much of it has each of the two colours beside it that explain it best. `look_further`: if they
        // don't explain it, those a little further away are asked, too
        size_t one = 0, other = 0;
        float least = 1e9f, part = 0;
        for (int far = 2; far <= far_most && least > kOff; far++) {
            uint32_t near = 0;
            for (int v = std::max(i / w - far, 0); v <= std::min(i / w + far, h - 1); v++)
                for (int u = std::max(i % w - far, 0); u <= std::min(i % w + far, w - 1); u++)
                    if (const int p = pure[size_t(v) * w + u]; p >= 0) near |= 1u << p;
            for (size_t a = 0; a < colors.size(); a++)
                for (size_t b = a; b < colors.size(); b++) {
                    if (near && !(near >> a & near >> b & 1)) continue;
                    const float t = part_of(cleaned[i], colors[a], colors[b]), off = difference(mixture(colors[a], colors[b], t), cleaned[i]);
                    if (off < least) least = off, one = a, other = b, part = t;
                }
        }
        flat_drawing.shares[size_t(place[one])][size_t(i)] += 1 - part;
        flat_drawing.shares[size_t(place[other])][size_t(i)] += part;
    }
    const std::vector<Piece> pieces = fit(flat_drawing, trace, edge);
    if (pieces.empty()) edge = simple_edge(flat_drawing.drawn, w, h);
    if (!edge.empty() && !same_edge(d, edge)) edge.clear();
    if (!pieces.empty()) {
        std::vector<Color> made(large.size(), colors[size_t(order[0])]);
        for (const Piece& p : pieces) paint(made, p.cover, order[size_t(p.color)]);
        if (same_picture(d, colors, cleaned, whole, made, large, 12, 15)) {
            large = std::move(made);
            return true;
        }
    }
    // otherwise the edge of each colour, traced
    std::vector<Color> made(large.size(), colors[size_t(order[0])]);
    for (int n = 1; n < int(order.size()); n++) {
        const std::vector<uint8_t> cover = trace(n, [](int, int) { return true; });
        if (cover.empty()) return false;
        paint(made, cover, order[size_t(n)]);
    }
    if (!same_picture(d, colors, cleaned, whole, made, large, 16, 50)) return false;
    large = std::move(made);
    return true;
}

void bring_back(const Drawing& d, const std::vector<Color>& cleaned, std::vector<Color>& large) {
    constexpr int kPart = 20;   // texels together: less is a line that became sharper, or a fault of the packing
    constexpr int kRounds = 3;  // each brings back the most of what is still missing
    constexpr float kLost = 18, kNone = 127.5f;
    const int w = d.w, h = d.h;
    std::vector<Color> small = from_afar(d, large);
    std::vector<uint8_t> wrong(cleaned.size()), back(cleaned.size());
    for (const bool missing : {true, false}) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const size_t i = size_t(y) * w + x;
                wrong[i] = d.texels[i] >> 31 && (missing ? off_from(cleaned[i], small, d, x, y, 1) : off_from(small[i], cleaned, d, x, y, 1)) > kLost;
            }
        for (int first = 0; first < w * h; first++) {
            if (!wrong[size_t(first)]) continue;
            const std::vector<int> all = together(wrong, w, h, first);
            if (int(all.size()) <= kPart) continue;
            for (const int i : all)
                for (int v = std::max(i / w - 1, 0); v <= std::min(i / w + 1, h - 1); v++)
                    for (int u = std::max(i % w - 1, 0); u <= std::min(i % w + 1, w - 1); u++) back[size_t(v) * w + u] = d.texels[size_t(v) * w + u] >> 31;
        }
    }
    if (std::ranges::none_of(back, [](uint8_t b) { return b; })) return;
    for (int n = 0; n < kRounds; n++) {
        std::vector<Color> left(cleaned.size(), {kNone, kNone, kNone});  // halved, so that less than none fits into a colour too
        for (size_t i = 0; i < left.size(); i++)
            for (int k = 0; back[i] && k < 3; k++) left[i][k] += (cleaned[i][k] - small[i][k]) / 2;
        for (int y = 0; y < h * kTimes; y++)
            for (int x = 0; x < w * kTimes; x++) {
                const Color more = enlarged(left, w, h, kTimes, x, y);
                Color& to = large[size_t(y) * w * kTimes + x];
                for (int k = 0; k < 3; k++) to[k] = std::clamp(to[k] + (more[k] - kNone) * 2, 0.0f, 255.0f);
            }
        small = from_afar(d, large);
    }
}

void fill_edge(const Drawing& d, const std::vector<uint8_t>& edge, std::vector<Color>& large) {
    constexpr int kAround = 2, kFew = 16;       // places of the large drawing that may have such a colour
    constexpr float kOther = 40, kSeen = 64;    // of 255
    const int w = d.w, h = d.h, wide = w * kTimes, high = h * kTimes;
    // the nearest of the colours between those that the disc has around a texel
    const auto own = [&](const Color& c, int x, int y, int around) {
        Color low{255, 255, 255}, top{}, out = c;
        bool any = false;
        for (int v = std::max(y - around, 0); v <= std::min(y + around, h - 1); v++)
            for (int u = std::max(x - around, 0); u <= std::min(x + around, w - 1); u++)
                if (const uint32_t t = d.texels[size_t(v) * w + u]; t >> 31) {
                    any = true;
                    for (int k = 0; k < 3; k++) low[k] = std::min(low[k], float(t >> 8 * k & 255)), top[k] = std::max(top[k], float(t >> 8 * k & 255));
                }
        for (int k = 0; any && k < 3; k++) out[k] = std::clamp(c[k], low[k], top[k]);
        return out;
    };
    const auto drawn = [&](int x, int y) { return bool(d.texels[size_t(y / kTimes) * w + x / kTimes] >> 31); };
    const auto off = [&](int x, int y) {
        const Color &c = large[size_t(y) * wide + x], n = own(c, x / kTimes, y / kTimes, kAround);
        return std::max({std::abs(c[0] - n[0]), std::abs(c[1] - n[1]), std::abs(c[2] - n[2])}) > kOther;
    };
    int other = 0;
    for (int y = 0; y < high; y++)
        for (int x = 0; x < wide; x++) other += edge[size_t(y) * wide + x] >= kSeen && !drawn(x, y) && off(x, y);
    if (other <= kFew) return;
    // from what is drawn outwards, one place further each time; the network has let the empty ones in there too
    std::vector<uint8_t> known(large.size());
    for (int y = 0; y < high; y++)
        for (int x = 0; x < wide; x++) {
            if (!drawn(x, y)) continue;
            const int u = x / kTimes, v = y / kTimes;
            bool rim = false;
            for (int b = std::max(v - 1, 0); b <= std::min(v + 1, h - 1); b++)
                for (int a = std::max(u - 1, 0); a <= std::min(u + 1, w - 1); a++) rim |= !(d.texels[size_t(b) * w + a] >> 31);
            Color& c = large[size_t(y) * wide + x];
            if (rim) c = own(c, u, v, 1);
            known[size_t(y) * wide + x] = 1;
        }
    for (int n = 0; n < kAround * kTimes; n++) {
        std::vector<std::pair<size_t, Color>> now;
        for (int y = 0; y < high; y++)
            for (int x = 0; x < wide; x++) {
                if (known[size_t(y) * wide + x]) continue;
                Color sum{};
                float count = 0;
                for (int v = std::max(y - 1, 0); v <= std::min(y + 1, high - 1); v++)
                    for (int u = std::max(x - 1, 0); u <= std::min(x + 1, wide - 1); u++) {
                        const size_t j = size_t(v) * wide + u;
                        if (!known[j]) continue;
                        for (int k = 0; k < 3; k++) sum[k] += large[j][k];
                        count++;
                    }
                if (!count) continue;
                for (float& c : sum) c /= count;
                now.push_back({size_t(y) * wide + x, sum});
            }
        for (const auto& [at, color] : now) large[at] = color, known[at] = 1;
    }
}

}  // namespace redraw
