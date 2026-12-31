// Exact shapes, polygons, ovals and lines with a colour, one on top of the other, and the few that are drawn anew by hand.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "pixels.h"

namespace redraw {

// kTimes as large as w x h texels, red in the lowest byte.
// `layers`, from the lowest on, each a shape and what fills it, all in texels of the original:
// P round n x y ...: a polygon, `round` larger on all sides with round corners; E x y a b angle: an oval;
// S half n x0 y0 x1 y1 ...: lines with round ends, `half` of their width.
// f colour; l angle n at colour ...: a run of colours along that angle; r x y a b n at colour ...: from a middle outwards, as an oval;
// -: a hole. '=' before it: its opacity takes the place of what lies below. A colour is red, green, blue, opacity in hex.
std::vector<uint32_t> paint(int w, int h, const char* layers);
// A number for `layers`, whatever language the system has.
std::string number(double v, int decimals = 3);
// What is empty gets the colour beside it, as it is filtered with that.
void color_empty(std::vector<uint32_t>& picture, int w, int h);

// How opaque one of the Pure Hearts is, kTimes as large; empty: it is none of them.
std::vector<uint8_t> heart_outline(uint64_t texture, int w, int h);
// Gives a Pure Heart, drawn kTimes as large, a glare along its edge in place of the white bar and dot.
void heart_glare(uint64_t texture, int w, int h, std::vector<Color>& large);
// Draws the edge of corrugated cardboard that the game's logo stands on, which is three texels high, kTimes as large.
void cardboard(uint64_t texture, int w, int h, std::vector<Color>& large);

}  // namespace redraw
