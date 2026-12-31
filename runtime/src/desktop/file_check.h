// "Check game file": reads all of the player's copy, in the options and on the page after a crash
#pragma once
#include <string>

#include "stage.h"

namespace desktop::file_check {

bool ask(Stage& stage, const std::string& game);  // false: the window was closed
void start(const std::string& game);              // in the options
void tick();
void reset();

}  // namespace desktop::file_check
