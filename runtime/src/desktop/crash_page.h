#pragma once
#include <string>

#include "stage.h"

namespace desktop {

bool tell_of_crash(Stage& stage, const windows::Options& options, const std::string& logs);  // false: the player quits

}  // namespace desktop
