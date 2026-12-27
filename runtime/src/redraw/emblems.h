// The emblem on Mario's and Luigi's hats is a few texels wide, too little for the network. It is a stack of closed shapes:
// the hat, a white oval that the brim cuts off, the letter, and the line along the brim. They are drawn as such.
#pragma once
#include <cstdint>
#include <vector>

#include "pixels.h"

namespace redraw {

struct Emblem;
const Emblem* emblem_of(uint64_t texture, const Drawing& d);  // nullptr: the drawing has none
// the hat without its emblem: the colours around it go on below
void take_off(const Emblem& e, Drawing& d);
// `alpha`: of the drawing kTimes as large
void put_on(const Emblem& e, const Drawing& d, std::vector<Color>& large, std::vector<uint8_t>& alpha);

}  // namespace redraw
