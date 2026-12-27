// What is made once on this device, before the game starts for the first time: its compiled code (recomp/build_code.h) and
// the larger drawings of its figures (redraw/make_figures.h). The code keeps the processor busy, the drawings the graphics chip.
#pragma once
#include <string>

#include "game.h"

namespace preparing {

bool ready(const game::Game& game);
// Makes what is missing; takes minutes. "" or why there is no code. Without the drawings the game shows its own.
std::string run(const game::Game& game);
unsigned done();  // of 10000
// ends run(), until the next allow()
void cancel();
void allow();
bool cancelled();

}  // namespace preparing
