// The emblem on Mario's and Luigi's hats is a few texels wide, too little for the network. It is measured in the player's picture as
// what it is, a plain letter on a white oval that the brim cuts off with its line, and drawn as such.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "pixels.h"

namespace redraw {

struct Emblem;
std::shared_ptr<const Emblem> emblem_of(uint64_t texture, const Drawing& d);  // null: the drawing has none, or it can't be measured
// the hat without its emblem: the colours around it go on below
void take_off(const Emblem& e, Drawing& d);
void put_on(const Emblem& e, const Drawing& d, std::vector<Color>& large);  // `large`: the drawing kTimes as large

}  // namespace redraw
