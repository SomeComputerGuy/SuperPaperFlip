// SPDX-License-Identifier: MPL-2.0
// A picture that shows more than the game's 16:9. All of the game's pixels move closer to the middle of its screen, so that
// what lies beside it (or above and below) is in the picture memory, too. What fills the screen from edge to edge, as fades,
// backgrounds and copies of the whole picture, goes on doing so.
#pragma once
#include <array>
#include <vector>

#include "gx/frame.h"

namespace gx {

constexpr float kScreenWidth = 608, kScreenHeight = 480;  // of the picture memory: what the game shows

struct Side {  // of a pixel's place: from left to right or from top to bottom
    float times = 1, plus = 0;
    float operator()(float v) const { return v * times + plus; }
};
struct Placement {
    Side x, y;
    // Other rows for the first two of a texture coordinate's matrix. A background goes on beyond the game's screen, and so do
    // the edges of a picture that lies over the scene, as darkness with a light in it. What looks up its own place on the
    // screen in a copy of it finds that closer to the middle.
    struct Coordinate {
        uint32_t number;
        std::array<Row, 2> rows;
    };
    std::vector<Coordinate> coordinates;
};
struct CopiedTextures {  // a bit for each of the eight
    uint32_t any = 0;           // made from the screen, so all that is seen there is in it already
    uint32_t across = 0, down = 0;  // from its left to its right edge, from the top to the bottom
};

struct Wide {
    float x = 1, y = 1;  // how much more is seen
    bool on() const { return x != 1 || y != 1; }
    bool operator==(const Wide&) const = default;

    // Of one draw call.
    Placement of(const Frame& frame, const DrawCall& draw, const Pipeline& pipeline, const std::vector<uint32_t>& cached, const CopiedTextures& copied) const;
    // Where [from, to] of the screen is: the edges of the screen stay, others move. `both`: only if it reaches from one to the other.
    static void part(float& from, float& to, float size, float times, bool both);
};

}  // namespace gx
