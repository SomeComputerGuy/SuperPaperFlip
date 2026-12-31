// SPDX-License-Identifier: MPL-2.0
// 120, 180 or 240 pictures a second in place of the game's 60. The game's own step stays as it is, 60 times a second and at the
// same times, so that it plays exactly as before. In between, what it asked to be drawn is drawn again, a part of the way further
// (rate.cpp; the places in the program are in rate_places.inc). At 60 none of them does anything.
#pragma once
#include <cmath>
#include <string>
#include <vector>

#include "../recomp/program.h"
#include "../recomp/source.h"

namespace rate {

void want(int pictures);  // 60, 120, 180 or 240 a second, from any thread; the running game changes within a sixtieth
int parts();              // pictures in a sixtieth, on the game's thread

// Whether each picture stands equally long
inline bool even(int fps, float hz) {
    const int n = (int)(hz / fps + 0.5f);
    return n > 0 && std::abs(hz - n * fps) <= 0.02f * hz;
}

// Adds the instructions of this program. false: a program we don't know.
bool find_sites(const recomp::Program& program, std::vector<recomp::Site>& sites, std::string& err);

}  // namespace rate
