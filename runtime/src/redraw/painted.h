// The game's simple pictures (buttons, frames, eyes, blocks) as what they are: polygons, ovals and lines with a colour, one on top of the
// other. Nothing of the original is needed to paint them but its name.
#pragma once
#include <cstdint>
#include <vector>

namespace redraw {

struct Painting;

// nullptr: it is none of them
const Painting* painting_of(uint64_t texture, int w, int h);

// kTimes as large, red in the lowest byte. What is empty has the colour beside it, as it is filtered with that.
std::vector<uint32_t> paint(const Painting& p);

// How opaque one of the Pure Hearts is, kTimes as large; empty: it is none of them.
std::vector<uint8_t> heart_outline(uint64_t texture, int w, int h);

}  // namespace redraw
