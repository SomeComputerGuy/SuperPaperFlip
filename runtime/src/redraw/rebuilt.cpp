#include "rebuilt.h"

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <variant>

#include "even.h"
#include "fitter.h"
#include "models.h"
#include "painted.h"

namespace redraw {

struct Even {
    float blur;
};
// It was drawn texel by texel, of straight sides only: each stays a square. Those that differ by no more than `soft` of 255 are light
// and shadow, and go over into each other.
struct Squares {
    int soft = 0;
};

struct Way {
    uint64_t texture;
    int w, h;
    std::variant<Look, Model, Even, Squares> how;
};

namespace {

constexpr Way kWays[] = {
#include "rebuilt.inc"
};
static_assert(std::ranges::is_sorted(kWays, {}, &Way::texture));

constexpr Beside kLetters{"eff/us/effdata_sub_pure_heart_get.tpl", 0x15784CCDFDD14332};

}  // namespace

const Way* way_of(uint64_t texture, int w, int h) {
    const auto way = std::ranges::lower_bound(kWays, texture, {}, &Way::texture);
    return way != std::end(kWays) && way->texture == texture && way->w == w && way->h == h ? way : nullptr;
}

const Beside* beside(const Way& way) {
    const Model* const model = std::get_if<Model>(&way.how);
    return model && *model == Model::Intelligent ? &kLetters : nullptr;
}

static std::vector<uint32_t> squares_of(const Drawing& d, int soft) {
    const int w = d.w * kTimes, h = d.h * kTimes;
    const auto near = [&](uint32_t a, uint32_t b) {
        for (int c = 0; c < 32; c += 8)
            if (std::abs(int(a >> c & 255) - int(b >> c & 255)) > soft) return false;
        return a >> 24 && b >> 24;
    };
    // the texel beside this one on the side where the place lies, and how much of it there is
    const auto beside = [](int at, int size) {
        const int texel = at / kTimes, place = at % kTimes * 2 + 1 - kTimes;
        return std::pair{std::clamp(texel + (place < 0 ? -1 : 1), 0, size - 1), float(std::abs(place)) / (2 * kTimes)};
    };
    std::vector<uint32_t> out(size_t(w) * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const auto [u, across] = beside(x, d.w);
            const auto [v, down] = beside(y, d.h);
            const auto at = [&](int a, int b) { return d.texels[size_t(b) * d.w + a]; };
            const auto mixed = [&](int c, int row) {
                const uint32_t one = at(x / kTimes, row), other = at(u, row);
                const float from = float(one >> c & 255);
                return near(one, other) ? from + (float(other >> c & 255) - from) * across : from;
            };
            const bool flows = near(at(x / kTimes, y / kTimes), at(x / kTimes, v));
            uint32_t& to = out[size_t(y) * w + x];
            for (int c = 0; c < 32; c += 8) {
                const float here = mixed(c, y / kTimes);
                to |= uint32_t((flows ? here + (mixed(c, v) - here) * down : here) + 0.5f) << c;
            }
        }
    color_empty(out, w, h);
    return out;
}

std::vector<uint32_t> rebuilt(const Way& way, const Drawing& d, const Drawing* beside, const Stop& stop) {
    if (const Squares* const squares = std::get_if<Squares>(&way.how)) return squares_of(d, squares->soft);
    if (const Even* const even = std::get_if<Even>(&way.how)) return even_colors(d, even->blur);
    const Look* const look = std::get_if<Look>(&way.how);
    const std::vector<Layer> layers = look ? find_shapes(d, *look, stop) : measure(d, std::get<Model>(way.how), beside, stop);
    return layers.empty() ? std::vector<uint32_t>{} : paint(d.w, d.h, text(layers, d.w, d.h).c_str());
}

}  // namespace redraw
