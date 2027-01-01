#pragma once

namespace desktop::profiles {

// Without any settings yet, those that suit this device; a device without a profile keeps the usual ones.
void first_start();
void as_new();  // the same over those that are there
// what an option is when the player has not changed it
int usual(const char* option, int otherwise);
void reset_picture();  // what a slow or faulty graphics chip may not take goes back to its start

}  // namespace desktop::profiles
