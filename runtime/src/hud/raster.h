// SPDX-License-Identifier: MPL-2.0
// Draws shapes with smooth edges into a picture. From Paint Splash.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace hud {

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
};

struct Image;
using ImagePtr = std::shared_ptr<const Image>;

struct Image {
    Image(int w, int h, std::vector<uint8_t> premultiplied);
    static ImagePtr straight(int w, int h, std::vector<uint8_t> rgba);
    ImagePtr smaller() const;
    const int w, h;
    const uint64_t id;
    const std::vector<uint8_t> pixels;

private:
    mutable ImagePtr half_;
};

struct Hull {
    float x[3], y[3];
};
using Outline = std::vector<Hull>;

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

    Mask mask(const Outline& shape, float grow = 0, float down = 0) const;
    void clip(Mask to, bool outside = false) { clips_.push_back({std::move(to), outside}); }
    void unclip() { clips_.pop_back(); }

    void fill(const Mask& mask, uint32_t rgb, float alpha = 1);
    void shadow(const Mask& mask, float dx, float dy, float blur, uint32_t color);
    void turned(const Image& from, float x, float y, float w, float h, float degrees, float alpha = 1, const uint32_t* only = nullptr);
    void image(const Image& from, float x, float y, float w, float h, float alpha = 1, const uint32_t* only = nullptr) {
        turned(from, x + w / 2, y + h / 2, w, h, 0, alpha, only);
    }

private:
    struct Clip {
        Mask mask;
        bool outside;
    };
    uint8_t seen(int x, int y) const;

    int w_, h_;
    std::vector<uint8_t> pixels_;
    std::vector<Clip> clips_;
};

ImagePtr rimmed(const ImagePtr& image, float edge);

}  // namespace hud
