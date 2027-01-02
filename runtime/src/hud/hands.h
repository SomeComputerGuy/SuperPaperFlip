// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstdint>
#include <string>

namespace hud {

struct Hands {
    enum Key : uint32_t { Accept = 1, Back = 2, Mario = 4, Guide = 8, Up = 16, Down = 32, Left = 64, Right = 128 };
    uint32_t keys = 0;
    float x = 0, y = 0, zoom = 0;
};
struct Marks { std::string move, zoom, map, mario, letter, row, back, guide; };

}  // namespace hud
