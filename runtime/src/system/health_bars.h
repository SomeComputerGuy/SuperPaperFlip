// SPDX-License-Identifier: MPL-2.0
// How much HP each enemy has left, for all who show it, and a bar under each that can take more than one point of damage.
#pragma once
#include <cstdint>
#include <vector>

namespace health_bars {

// By the number of the enemy's kind. What belongs to a boss or is a copy of it is none.
bool is_boss(uint32_t kind);
struct Health { int now, most; };
// Of an entry in the game's list of enemies. 0: it has none of its own, or it is not seen.
Health health(uint32_t npc);

struct Where {
    uint32_t npcs, player, cameras;  // where the program has them
};
// The graphics commands that draw the bars of this moment; empty if there are none.
const std::vector<uint8_t>& commands(const Where& where);

}  // namespace health_bars
