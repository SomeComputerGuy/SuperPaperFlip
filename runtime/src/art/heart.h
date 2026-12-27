// SPDX-License-Identifier: MPL-2.0
// The Pure Hearts as they are at the end of a chapter: the game's glass heart that turns, with little hearts inside.
#pragma once
#include <array>
#include <vector>

#include "picture.h"

namespace art {

constexpr int kPureHearts = 8;  // red, orange, yellow, green, light blue, blue, purple, white

// `count` pictures of `wide` x `tall` for each, evenly over kHeartTurn frames, after which it looks the same again.
// Empty: the files (eff/effdata.dat, eff/effdata.tpl) are others.
constexpr float kHeartTurn = 90;
std::array<std::vector<Picture>, kPureHearts> pure_hearts(const Bytes& models, const Bytes& textures, int count, int wide, int tall);

}  // namespace art
