// The pictures that are drawn in another way than by an earlier version of the app. The player's device draws only these again, and
// keeps the others.
//
// Whoever changes how pictures are drawn: redraw the pictures of all versions of the game before and after it, on the same graphics
// chip, and let redraw_pictures --changed write changed.inc anew.
#pragma once
#include <algorithm>
#include <cstdint>
#include <span>

namespace redraw {

struct Changed {
    uint64_t texture;
    uint32_t rules;  // the number of the last change
};
constexpr Changed kChanged[] = {
#include "changed.inc"
};
constexpr uint32_t kRules = std::ranges::max(kChanged, {}, &Changed::rules).rules;
static_assert(kRules <= 0xFFFF && std::ranges::adjacent_find(kChanged, std::ranges::greater_equal{}, &Changed::texture) == std::end(kChanged));

// 0: never
constexpr uint32_t changed_by(uint64_t texture) {
    const Changed* const c = std::ranges::lower_bound(kChanged, texture, {}, &Changed::texture);
    return c != std::end(kChanged) && c->texture == texture ? c->rules : 0;
}

}  // namespace redraw
