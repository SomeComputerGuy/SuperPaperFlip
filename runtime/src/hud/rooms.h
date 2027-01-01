// SPDX-License-Identifier: MPL-2.0
// A room's shapes from the disc's file of it, for the small maps of the rooms where the player is not.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "live.h"

namespace hud {

// `packed`: map/<file>.bin. Null: it is damaged, or of another room.
std::shared_ptr<const Live> read_room(const std::string& file, const std::vector<uint8_t>& packed, std::string& err);

}  // namespace hud
