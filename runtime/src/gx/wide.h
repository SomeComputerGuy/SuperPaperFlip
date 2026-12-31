// SPDX-License-Identifier: MPL-2.0
// A picture that shows more than the game's 16:9. All of the game's pixels move closer to the middle of its screen, so that
// what lies beside it (or above and below) is in the picture memory, too. What fills the screen from edge to edge, as fades,
// backgrounds and copies of the whole picture, goes on doing so.
#pragma once
#include <optional>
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
    // A background goes on beyond the game's screen, and so do the edges of a picture that lies over the scene, as darkness
    // with a light in it: the rows of the texture's matrix.
    std::optional<std::array<Row, 2>> texture;
};

struct Wide {
    float x = 1, y = 1;  // how much more is seen
    bool on() const { return x != 1 || y != 1; }
    bool operator==(const Wide&) const = default;

    // Of one draw call. `copied`: its picture was made from the screen, so all that is seen is in it already.
    Placement of(const Frame& frame, const DrawCall& draw, const Pipeline& pipeline, const std::vector<uint32_t>& cached, bool copied) const;
    // Where [from, to] of the screen is: the edges of the screen stay, others move. `both`: only if it reaches from one to the other.
    static void part(float& from, float& to, float size, float times, bool both);
};

}  // namespace gx
