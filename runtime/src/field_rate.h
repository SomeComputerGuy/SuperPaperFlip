// SPDX-License-Identifier: MPL-2.0
// The console shows 59.94 fields a second, most displays 60: one picture stays for two of the display's about every 17 s.
#pragma once
#include <algorithm>
#include <cmath>

// How many fields a second the game runs at on a display with `shown` pictures a second (0: not known): evenly with it when
// that is no more than half a percent away. A little less than exactly, as the two clocks are never the same: a game that
// is faster than the display fills the queue of pictures, and every button is felt later from then on.
inline double field_rate(double fields, double shown) {
    constexpr double kNear = 0.005, kLess = 0.0002;
    if (fields <= 0 || shown <= 0) return fields;
    const double even = shown / std::max(1.0, std::round(shown / fields));
    return std::abs(even / fields - 1) <= kNear ? even * (1 - kLess) : fields;
}
