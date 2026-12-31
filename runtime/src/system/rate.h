// SPDX-License-Identifier: MPL-2.0
// 120, 180 or 240 pictures a second in place of the game's 60. The game's own step stays as it is, 60 times a second and at the
// same times, so that it plays exactly as before. In between, what it asked to be drawn is drawn again, a part of the way further
// (rate.cpp; the places in the program are in rate_places.inc). At 60 none of them does anything.
#pragma once
#include <string>
#include <vector>

#include "../recomp/program.h"
#include "../recomp/source.h"
#include "natives.h"

namespace rate {

void want(int pictures);  // 60, 120, 180 or 240 a second, from any thread; the running game changes within a sixtieth
int wanted();             // that number
int parts();              // pictures in a sixtieth, on the game's thread
bool of_the_game();       // the game counts this retrace; on its thread
bool possible();          // the program has the places
// On the game's thread while it draws
bool again();             // the same step once more
float left();             // how much of the way of this step what moves still has to go after this picture; 0 at 60

// Adds the instructions of this program, which is one that we know or was made from it (`map`). One that was changed at these places
// stays at 60.
bool find_sites(const recomp::Program& program, const console::Map& map, std::vector<recomp::Site>& sites, std::string& err);

}  // namespace rate
