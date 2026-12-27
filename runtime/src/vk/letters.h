// The game's letters are small grey pictures, soft when they are shown large. From Paint Splash.
#pragma once
#include <cstdint>

namespace letters {

// Twice as wide and high, with crisp edges: `in` has w * h bytes, `out` gets four times as many.
void enlarge(const uint8_t* in, int w, int h, uint8_t* out);

}  // namespace letters
