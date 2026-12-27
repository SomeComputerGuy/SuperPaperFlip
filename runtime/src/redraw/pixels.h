// What a drawing of the game needs besides the enlarging itself (enlarge.h): it was packed into blocks of 4 x 4 texels
// with few colours each, and has a hard cut-out edge.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace redraw {

constexpr int kTimes = 4;  // how much larger a drawing becomes

using Color = std::array<float, 3>;  // red, green, blue, 0 to 255

struct Drawing {
    int w = 0, h = 0;
    std::vector<uint32_t> texels;  // red in the lowest byte
};

// Its colours, spread to where nothing is drawn. Where three areas meet in a block, the packing left mixtures of their
// colours that nobody drew: they get the colour of the area that lies there.
std::vector<Color> cleaned(const Drawing& d);

// How much of each texel is drawn, 0 to 255, for the drawing kTimes as large: its cut-out edge as smooth curves.
std::vector<uint8_t> outline(const Drawing& d);

// The same for a closed polygon; corners in texels of the small drawing.
std::vector<uint8_t> filled(const std::vector<std::array<float, 2>>& corners, int w, int h);

// The enlarging shifts flat colours a little: brings `large`, kTimes as large, back to those of `original`.
void correct_colors(std::vector<Color>& large, const std::vector<Color>& original, const Drawing& d);

}  // namespace redraw
