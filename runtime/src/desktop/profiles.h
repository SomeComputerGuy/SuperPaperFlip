#pragma once

namespace desktop::profiles {

// Without any settings yet, those that suit this device; a device without a profile keeps the usual ones.
void first_start();
// what an option is when the player has not changed it
int usual(const char* option, int otherwise);
void reset_picture();

}  // namespace desktop::profiles
