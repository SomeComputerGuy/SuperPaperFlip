// SPDX-License-Identifier: MPL-2.0
// 120, 180 or 240 pictures a second in place of the game's 60. The game runs as it does at 60, to the tick: its steps, its interrupts
// and its own picture of each step. While it waits for the retrace at which it draws a step, the same step is drawn before, a part of
// the way from the one before, and nothing of that stays in the console (aside.h). So its game cannot be another one.
// The places in the program are in rate_places.inc. At 60 they do nothing.
#pragma once
#include <string>
#include <vector>

#include "../recomp/program.h"
#include "../recomp/source.h"
#include "natives.h"

namespace rate {

void want(int pictures);  // 60, 120, 180 or 240 a second, from any thread; the running game changes at the next retrace
int wanted();             // that number
bool possible();          // the program has the places
// On the game's thread, before each picture between: the host may wait until it is due, `part` of `parts` of a sixtieth after the retrace.
extern void (*g_before_picture)(int part, int parts);

// On the game's thread while it draws
bool again();             // the same step once more
float left();             // how much of the way of this step what moves still has to go after this picture; 0: none, the game's own picture

void retrace(Cpu* c);     // the console's
void state_loaded();

// Adds the instructions of this program, which is one that we know or was made from it (`map`). One that was changed at these places
// stays at 60.
bool find_sites(const recomp::Program& program, const console::Map& map, std::vector<recomp::Site>& sites, std::string& err);

}  // namespace rate
