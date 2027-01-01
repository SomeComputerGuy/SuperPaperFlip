// SPDX-License-Identifier: MPL-2.0
// The small pictures on the map of the second screen, made from the player's own disc.
#pragma once
#include <array>
#include <string>

#include "../disc/partition.h"
#include "figure.h"
#include "picture.h"

namespace art {

enum class Sign : uint8_t { Door, Shop, People, Places, Things, Save, Mario, Peach, Bowser, Luigi, Hint,  // Hint: the game's red "?"
                            Inn, Fortune, Cards, Cook, Bar, Goal, Lock, Peg, Block, Spring, Cloud };
constexpr int kSigns = 22, kFirstHead = 6;
// The kind that a sign belongs to, one of those before the heads: the player shows or hides these. Hint and the heads belong to none (they are their own).
constexpr Sign group(Sign s) { return s >= Sign::Inn && s <= Sign::Bar ? Sign::Shop : s >= Sign::Goal ? Sign::Places : s; }
constexpr int kSignTall = 160;  // pixels: the largest a sign is shown on the screens there are
using Signs = std::array<Picture, kSigns>;  // one that the disc doesn't have, or that is damaged, is empty
Signs read_signs(disc::Partition& disc, const Larger& larger = {});

// A figure of the game in its first motion, or in the one of this name, cut out and so many pixels high; empty: it is damaged.
Picture figure_sign(disc::Partition& disc, const std::string& name, const std::string& motion, int tall, const Larger& larger = {});
// A picture of a room's file (map/<room>.bin) by the name it has there; of that the part from left, top to right, bottom (0 to 1) with
// its corners rounded by this part of its height. Empty: it isn't there, or damaged.
struct Cut { float left = 0, top = 0, right = 1, bottom = 1, round = 0; };
Picture room_sign(disc::Partition& disc, const std::string& room, const std::string& name, const Cut& cut, const Larger& larger = {});
// Triangles with parts of `sheet` as a picture of `box`, with smooth edges.
Picture flattened(const std::vector<Corner>& corners, const Picture& sheet, const Box& box, int tall);

}  // namespace art
