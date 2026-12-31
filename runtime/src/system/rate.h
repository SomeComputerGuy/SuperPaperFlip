// SPDX-License-Identifier: MPL-2.0
// 120 steps a second in place of the game's 60. The game follows elapsed time in most of what it does; what counts steps
// is changed at single places (rate_places.inc), and what isn't changed yet runs whole, in every second step (rate.cpp).
// At 60 none of these places does anything.
#pragma once
#include <string>
#include <vector>

#include "../recomp/program.h"
#include "../recomp/source.h"

namespace rate {

void want(int steps);  // 60 or 120 a second, from any thread; the running game changes at its next step

// Adds the instructions of this program. false: a program we don't know.
bool find_sites(const recomp::Program& program, std::vector<recomp::Site>& sites, std::string& err);

}  // namespace rate
