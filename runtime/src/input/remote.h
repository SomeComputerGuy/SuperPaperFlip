// SPDX-License-Identifier: MPL-2.0
// What the game gets to know of the player's hands: a Wii Remote held sideways. Everything that steers the game ends up
// as this: keyboard, controllers, touch and mouse (controls.h), or a recording (recording.h).
#pragma once
#include <cstdint>

namespace input {

// the Remote's buttons as the console's library numbers them; the directions as the player sees them, with the
// directional pad under the left thumb
enum Button : uint32_t {
    kDown = 0x0001, kUp = 0x0002, kRight = 0x0004, kLeft = 0x0008, kPlus = 0x0010,
    kTwo = 0x0100, kOne = 0x0200, kB = 0x0400, kA = 0x0800, kMinus = 0x1000,
    kButtons = 0x1F1F
};

struct Remote {
    uint32_t buttons = 0;
    bool fast = false;                // the button that makes a scene run faster: none of the Remote's (system/scenes.h)
    bool pointing = false;            // at the picture
    float x = 0, y = 0;               // where: -1 to 1 from its left to its right and from its top to its bottom
    bool shake = false;               // it is shaken, at least once and as long as this stays
    // What its sensor feels, in g: towards the player's right hand (z), away from the buttons (y), and the third
    // direction (x). Lying flat with the buttons up: 0, -1, 0. Turned like a steering wheel, z changes.
    float acceleration[3] = {0, -1, 0};
    float stick_x = 0, stick_y = 0;   // the left stick, -1 to 1, to the right and down, where it presses the directional pad (mods.h)
    bool operator==(const Remote&) const = default;
};

}  // namespace input
