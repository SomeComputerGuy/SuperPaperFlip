// Finds the exact shapes that a small picture is made of: boxes, ovals, polygons, stars, lines, each with a colour or a run of colours, one
// on top of the other. It needs nothing but the picture's texels.
#pragma once
#include <algorithm>
#include <functional>

#include "forms.h"
#include "pixels.h"

namespace redraw {

// How to look at a picture. By itself it tries some values for the first three and takes what explains the texels with the least.
struct Look {
    int apart = 0;   // texels beside each other are of different areas if they differ by so much; 0: try
    int thick = 2;   // an area is at least so many texels thick, the rest is the soft edge between two
    int ground = 0;  // which of the areas at the picture's edge lies below all others, the longest there first
    double hold = 0;  // more than 0: then all numbers together once more, held to what they were by so much
};

// Some pictures take many seconds. This is asked all the time while one is measured; if it is true, Stopped is thrown.
using Stop = std::function<bool()>;
struct Stopped {};
inline void stop_if(const Stop& stop) {
    if (stop && stop()) throw Stopped{};
}

// Empty: it is not made of such shapes.
std::vector<Layer> find_shapes(const Drawing& d, const Look& look, const Stop& stop = {});

struct Mask {
    int w, h;
    std::vector<uint8_t> on;
    Mask(int w, int h, bool all = false) : w(w), h(h), on(size_t(w) * h, all) {}
    uint8_t& at(int x, int y) { return on[size_t(y) * w + x]; }
    bool at(int x, int y) const { return on[size_t(y) * w + x]; }
    size_t count() const { return size_t(std::ranges::count_if(on, [](uint8_t v) { return v; })); }
};

using Point = std::array<double, 2>;
// The outer edge of the largest part of a mask, along its texels.
std::vector<Point> edge_of(const Mask& m);
// Few corners for a line that is nowhere further away than `most`.
std::vector<Point> corners(const std::vector<Point>& line, double most, bool closed);

struct Filled {
    Filling filling;
    double off;
};
// One colour or a run of them for texels with these colours at these places. `straight`: of a shape with straight sides.
Filled fill(const std::vector<Rgba>& colors, const std::vector<Point>& at, bool straight);

// x of a x = b, with a symmetric; b has `sides` right sides beside each other. False: there is none.
bool solved(std::vector<double> a, std::vector<double>& b, size_t n, size_t sides = 1);

}  // namespace redraw
