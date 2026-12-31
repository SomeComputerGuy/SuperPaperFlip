// SPDX-License-Identifier: MPL-2.0
// 120, 180 or 240 steps a second in place of the game's 60. The game follows elapsed time in most of what it does; what counts steps
// is changed at single places (rate_places.inc), and what isn't changed yet runs whole, in the first step of each sixtieth (rate.cpp).
// At 60 none of these places does anything.
#pragma once
#include <cmath>
#include <string>
#include <vector>

#include "../recomp/program.h"
#include "../recomp/source.h"

namespace rate {

void want(int steps);  // 60, 120, 180 or 240 a second, from any thread; the running game changes within a sixtieth
int parts();           // steps in a sixtieth, on the game's thread

// Whether each picture stands equally long
inline bool even(int fps, float hz) {
    const int n = (int)(hz / fps + 0.5f);
    return n > 0 && std::abs(hz - n * fps) <= 0.02f * hz;
}

// Adds the instructions of this program. false: a program we don't know.
bool find_sites(const recomp::Program& program, std::vector<recomp::Site>& sites, std::string& err);

}  // namespace rate
