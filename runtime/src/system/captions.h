// SPDX-License-Identifier: MPL-2.0
// Sounds as text: what the game's sounds say, for players who don't hear them.
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

namespace captions {

struct Caption {
    const char* text;  // its name in the app's texts
    int side;          // -1: comes from the left, 1: from the right
};

// The text for a sound of the game ("SFX_..."); null for those that tell the player nothing new, as steps and the menus.
const char* text_for(std::string_view sound);

// Game thread: the game plays this sound at a position of the level (0: none), seen by this camera.
void heard(uint32_t name, uint32_t position, uint32_t camera);

std::vector<Caption> now();  // the newest last; any thread

}  // namespace captions
