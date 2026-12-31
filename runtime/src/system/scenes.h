// SPDX-License-Identifier: MPL-2.0
// Help for the player's hands and patience: a held button makes a scene run faster (live.cpp shows fewer of its pictures),
// text runs on while 1 and 2 are held, and a held button can count as pressed again and again. No scene is left out or
// ended early, and no question of the game is answered by it.
#pragma once
#include <cstdint>

#include "../input/remote.h"
#include "ppc.h"

namespace scenes {

// where the program has the player and the number of what the game is doing now; behind that one what it does next
void known_at(uint32_t player, uint32_t now);

// what the game gets of the player's hands; once in each of its steps
input::Remote read(input::Remote remote);
void after_field();  // on the game's thread

enum : uint32_t { kHint = 1, kFast = 2 };
uint32_t state();    // any thread. kHint: a scene has been running for a while, and the player may not know of the button
inline bool fast() { return state() & kFast; }
void stop();         // until the button is pressed again

void set_hold(bool on);  // a held button counts as pressed again and again

// before instructions of the game (mods.cpp)
void asks(Cpu* c);     // the player chooses something: the start of the function that repeats the directions
void turns_page(Cpu* c);
void pressed(Cpu* c);  // the end of the function that tells which buttons were pressed

}  // namespace scenes
