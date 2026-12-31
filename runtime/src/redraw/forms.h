// Exact shapes with few numbers each, in texels of a small picture, and pictures made of them: what fitter.h finds and painted.h paints.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace redraw {

enum class Kind {
    All,           // the whole picture
    Box,           // left, top, right, bottom
    RoundBox,      // the same, radius
    TurnedBox,     // middle, half width, half height, radius, angle
    OvalBox,       // left, top, right, bottom, the two radii of its corners
    Circle,        // middle, radius
    Oval,          // middle, two radii
    TurnedOval,    // the same, angle
    CutOval,       // middle, two radii, then the straight side: the angle it faces and how far it is from the middle
    Polygon,       // its corners
    RoundPolygon,  // how much larger it is on all sides, corners
    Star4, Star5,  // middle, radius, how deep it is cut, angle, how much larger on all sides
    Line,          // two ends, half its width
    Angle,         // three points, half the width
    Cross,         // two lines, half their width
    Arc,           // middle, radius, the angle of its middle, half the angle it covers, half its width
    Curve,         // a closed smooth curve by the points that pull it
};

// As painted.cpp reads it, whatever language the system has.
std::string number(double v, int decimals = 3);

struct Form {
    Kind kind;
    std::vector<double> p;
};

// How far each point is outside of it, less than 0 inside. `within` more than 0: the points are a row from left to right, and those
// farther from the edge than that only have to be on the right side of it.
void outside(const Form& f, const float* x, const float* y, size_t count, float* out, double within = 0);
// The size of a small change of each number, that moves an edge by about 1/5 texel.
std::vector<double> steps(const Form& f);

using Rgba = std::array<double, 4>;  // 0 to 255

struct Filling {
    char kind = 'f';              // as in painted.cpp: one colour, 'l' along an angle, 'r' from a middle outwards, '-' a hole
    std::array<double, 4> from{};  // the angle; or the middle and the two radii that count as 1
    std::vector<double> at;
    std::vector<Rgba> colors;
};

struct Layer {
    Form form;
    Filling filling;
    bool instead = false;  // its opacity takes the place of what lies below
};

// kTimes as large as the picture, colours times opacity, 0 to 1.
struct Sheet {
    int w, h;  // of the small picture
    std::vector<std::array<float, 4>> all;
};

// The part of a form that is in the picture.
struct Cover {
    int left, top, right, bottom;  // in the sheet
    std::vector<float> part;
};
Cover cover(const Form& f, int w, int h);
void lay(Sheet& to, const Cover& c, const Layer& l);
Sheet lay(const std::vector<Layer>& layers, const std::vector<Cover>& covers, int w, int h);
// As small as the picture again.
std::vector<std::array<float, 4>> shrunk(const Sheet& s);

// The layers as painted.cpp reads them.
std::string text(const std::vector<Layer>& layers, int w, int h);

}  // namespace redraw
