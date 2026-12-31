// The pictures that the network does not enlarge well, as they are small and made of exact shapes: icons, windows, bubbles, tiles. For
// each it is known here which way works best; what it looks like is measured in the player's own picture, but for a few plain ones.
#pragma once
#include <cstdint>
#include <vector>

#include "../art/picture.h"
#include "pixels.h"

namespace redraw {

struct Way;
const Way* way_of(uint64_t texture, int w, int h);  // nullptr: it is no such picture

// Another picture of the disc that is needed for it, or nullptr: its file and its name.
struct Beside {
    const char* file;
    uint64_t texture;
};
const Beside* beside(const Way& way);

// The picture kTimes as large, red in the lowest byte. Empty: it could not be measured.
std::vector<uint32_t> rebuilt(const Way& way, const Drawing& d, const Drawing* beside);

}  // namespace redraw
