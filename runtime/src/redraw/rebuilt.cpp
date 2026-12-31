#include "rebuilt.h"

#include <algorithm>
#include <variant>

#include "even.h"
#include "fitter.h"
#include "models.h"
#include "painted.h"

namespace redraw {

struct Even {
    float blur;
};

struct Way {
    uint64_t texture;
    int w, h;
    std::variant<Look, Model, Even> how;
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

std::vector<uint32_t> rebuilt(const Way& way, const Drawing& d, const Drawing* beside) {
    if (const Even* const even = std::get_if<Even>(&way.how)) return even_colors(d, even->blur);
    const Look* const look = std::get_if<Look>(&way.how);
    const std::vector<Layer> layers = look ? find_shapes(d, *look) : measure(d, std::get<Model>(way.how), beside);
    return layers.empty() ? std::vector<uint32_t>{} : paint(d.w, d.h, text(layers, d.w, d.h).c_str());
}

}  // namespace redraw
