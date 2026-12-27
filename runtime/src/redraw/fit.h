// The simple shapes in a drawing of few flat colours: ovals and rings, borders of one width round them, polygons, lines of one width
// with round ends.
// They are found as what they are, so that they come out as clean as paper cut-outs, however rough the texels are.
#pragma once
#include "pixels.h"

namespace redraw {

// One colour's part of the drawing, to be painted over those before it.
struct Piece {
    int color;                   // place in FlatDrawing::colors
    std::vector<uint8_t> cover;  // of each texel of the drawing kTimes as large, 0 to 255
};

struct FlatDrawing {
    int w = 0, h = 0;
    std::vector<Color> colors;               // from the outermost to the innermost
    std::vector<std::vector<float>> shares;  // of each colour in each texel; where nothing is drawn, the first has all
    std::vector<uint8_t> drawn;
};

// `trace(n, part)`: the cover of the places where the colours from `n` on are, for those parts of it that are no simple shape;
// `part(x, y)` tells for a texel whether it belongs to one.
using Trace = std::function<std::vector<uint8_t>(int n, const std::function<bool(int, int)>& part)>;

// `edge`: the cover of the whole drawing if its edge is simple, too, otherwise empty. Nothing if there is no simple shape in it.
std::vector<Piece> fit(const FlatDrawing& d, const Trace& trace, std::vector<uint8_t>& edge);

// The cover of a whole drawing whose edge is simple shapes, otherwise nothing.
std::vector<uint8_t> simple_edge(const std::vector<uint8_t>& drawn, int w, int h);

}  // namespace redraw
