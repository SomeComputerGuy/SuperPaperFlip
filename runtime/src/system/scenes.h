// SPDX-License-Identifier: MPL-2.0
// Help for the player's hands and patience: a held button makes a scene run faster (live.cpp shows fewer of its pictures),
// text runs on while 1 and 2 are held, and a held button can count as pressed again and again. No scene is left out or
// ended early, and no question of the game is answered by it.
#pragma once
#include <cstdint>
#include <string>

#include "../input/remote.h"
#include "ppc.h"

namespace scenes {

// where the program has these; `now` is the number of what the game is doing, and behind it is what it does next, `next_map` the
// name of the room for that, and behind it the one of its door
struct Addresses {
    uint32_t player = 0, now = 0, next_map = 0, title_name = 0;
};
void known_at(const Addresses& at);

// what the game gets of the player's hands; once in each of its steps
input::Remote read(input::Remote remote);
void after_field();  // on the game's thread

enum : uint32_t { kHint = 1, kFast = 2, kInRoom = 4 };
// any thread. kHint: a scene has been running for a while, and the player may not know of the button; kInRoom: to_title() works
uint32_t state();
inline bool fast() { return state() & kFast; }
uint32_t rooms_entered();  // counts them, also the same one again (game's thread)
std::string name_at(uint32_t place);  // of a room, as the program has it; "" for the place 0
std::string next_room();   // while the game goes from one room to another (game's thread)
void to_title();     // any thread: as after "Game Over", the game leaves the room and shows its title
void stop();         // until the button is pressed again

void set_hold(bool on);  // a held button counts as pressed again and again
void set_talk_on(bool on);  // speech goes on by itself while the button that jumps is held

// before instructions of the game (mods.cpp)
void asks(Cpu* c);     // the player chooses something: the start of the function that repeats the directions
void turns_page(Cpu* c);
void leaves_page(Cpu* c);
void pressed(Cpu* c);  // the end of the function that tells which buttons were pressed

}  // namespace scenes
