#pragma once
#include <cstdint>
#include <vector>

#include "canvas.h"

namespace ui {

struct Hull {
    float x[3], y[3];
};
using Shape = std::vector<Hull>;

struct Mask {
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<uint8_t> cover;
    uint8_t at(int px, int py) const { return px < x || py < y || px >= x + w || py >= y + h ? 0 : cover[(size_t)(py - y) * w + (px - x)]; }
};

class Raster {
public:
    Raster(int w, int h);
    int w() const { return w_; }
    int h() const { return h_; }
    uint8_t* at(int x, int y) { return &pixels_[((size_t)y * w_ + x) * 4]; }
    const uint8_t* at(int x, int y) const { return &pixels_[((size_t)y * w_ + x) * 4]; }
    ImagePtr take() { return std::make_shared<Image>(w_, h_, std::move(pixels_)); }

    Mask mask(const Shape& shape, float grow = 0, float down = 0) const;
    void fill(const Mask& mask, uint32_t rgb, float alpha = 1);

private:
    int w_, h_;
    std::vector<uint8_t> pixels_;
};

}  // namespace ui
