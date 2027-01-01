// SPDX-License-Identifier: MPL-2.0
// The ground of a room for its map, from the shapes that the player runs into.
#pragma once
#include <vector>

#include "live.h"
#include "room_plan.h"

namespace hud {

constexpr float kSmaller = 0.1f;  // the map's measure in the game's

// 3D: from above.
Ground ground_from_above(const Live& live);
// 2D: the shapes are drawn out in depth, so a cut through them at the player's depth is what one sees. What lies at other depths is cut in
// its middle; `fate` says which is which (Storeys::Own, Other).
Ground side_view(const Live& live, float depth, std::vector<uint8_t>& fate);
// Some rooms the game shows from behind: left and right change places, seen from above also front and back.
void turn_round(Ground& ground, bool from_above);
// Which shapes are at this depth. As long as the answer is the same, so is the view.
uint64_t depth_key(const Live& live, float depth);

}  // namespace hud
