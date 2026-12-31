// SPDX-License-Identifier: MPL-2.0
// A bar under each enemy that can take more than one point of damage: how much HP it has left.
#pragma once
#include <cstdint>
#include <vector>

namespace health_bars {

struct Where {
    uint32_t npcs, player, cameras;  // where the program has them
};
// The graphics commands that draw the bars of this moment; empty if there are none.
const std::vector<uint8_t>& commands(const Where& where);

}  // namespace health_bars
