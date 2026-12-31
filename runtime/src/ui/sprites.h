#pragma once
#include <unordered_map>
#include <vector>

#include "../art/scene.h"
#include "canvas.h"

namespace ui {

// What an art::Scene draws, on a canvas.
class Sprites {
public:
    std::vector<art::Sprite> all;
    std::vector<art::Corner> corners;

    void draw(Canvas& c);
    ImagePtr image(const art::Picture& p);
    void forget(const std::vector<int>& pictures);

private:
    std::vector<Vertex> mesh_;
    std::unordered_map<int, ImagePtr> images_;  // by their numbers
};

}  // namespace ui
