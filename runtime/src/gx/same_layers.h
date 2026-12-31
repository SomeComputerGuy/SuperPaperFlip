// SPDX-License-Identifier: MPL-2.0
// Pictures on top of each other. Some rooms paint their background as five layers of one size, each with a picture of
// its own that has holes; in others, as in Flipside, each also moves at its own speed. The graphics chip would look up all
// five for each pixel, though only the uppermost without a hole is seen. Such draws can be one: it looks from the front to
// the back and stops at the first one that is there.
#pragma once
#include <cstdint>
#include <vector>

#include "gx/frame.h"

namespace gx {

constexpr uint32_t kMostLayers = 8;

struct Layers {
    uint32_t count;
    bool moved;  // the pictures do not all lie at the same place
    uint32_t number() const { return count | (moved ? 16u : 0u); }
};
// How many draw calls from `first` on (before `end`) differ only in their texture, where it lies and in the colour of the
// material, and either replace a pixel or leave it as it is. At least 1, at most kMostLayers.
Layers same_layers(const Frame& frame, const std::vector<Pipeline>& pipelines, const std::vector<uint32_t>& cached, uint32_t first, uint32_t end);

// The textures of `count` layers in the slots 0, 1, ...
TextureSet textures_of_layers(const Frame& frame, uint32_t first, uint32_t count);

}  // namespace gx
