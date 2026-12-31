// The game's simple shapes (bars, frames, dots, eyes, bubbles) as what they are: polygons, ovals and lines with a colour, one on top of the
// other. Nothing of the original is needed to paint them but its name.
#pragma once
#include <cstdint>
#include <vector>

#include "pixels.h"

namespace redraw {

struct Painting;

// nullptr: it is none of them
const Painting* painting_of(uint64_t texture, int w, int h);

// kTimes as large, red in the lowest byte. What is empty has the colour beside it, as it is filtered with that.
std::vector<uint32_t> paint(const Painting& p);
// The same of a picture's layers as text, see painted.cpp
std::vector<uint32_t> paint(int w, int h, const char* layers);

// How opaque one of the Pure Hearts is, kTimes as large; empty: it is none of them.
std::vector<uint8_t> heart_outline(uint64_t texture, int w, int h);
// Gives a Pure Heart, drawn kTimes as large, a glare along its edge in place of the white bar and dot.
void heart_glare(uint64_t texture, int w, int h, std::vector<Color>& large);
// Draws the edge of corrugated cardboard that the game's logo stands on, which is three texels high, kTimes as large.
void cardboard(uint64_t texture, int w, int h, std::vector<Color>& large);

}  // namespace redraw
