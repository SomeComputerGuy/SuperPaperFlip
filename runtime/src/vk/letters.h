// The game's letters are small grey pictures, soft when they are shown large. They are drawn with their outlines instead.
#pragma once
#include <cstdint>
#include <vector>

namespace letters {

constexpr int kSteps = 2, kTimes = 1 << kSteps;

// `kTimes` as wide and high, then half of that, then `in` itself, which has w * h bytes.
std::vector<uint8_t> levels(const std::vector<uint8_t>& in, int w, int h);

}  // namespace letters
