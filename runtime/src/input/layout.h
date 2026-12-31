// SPDX-License-Identifier: MPL-2.0
// Which button and which place on a touch screen does what. Which key: desktop/pad_map.cpp.
#pragma once
#include <cstdint>

#include "controls.h"

namespace input {

// By place, the same on every controller: jump and "yes" on the right button, the Pixl's ability and "no" on the lower one,
// as 2 and 1 lie beside each other on the Remote. The upper one turns, and so does the right
// shoulder. Shaking lies on the triggers, away from the thumb that jumps. The left stick is the directional pad, the right stick
// moves the pointer. The Remote's B is not here: the game's manual has no use for it. The app's options have the place of "+"
// (console::Settings::own_options), and "-" opens the game's menu.
constexpr struct { PadButton button; Action action; } kPadLayout[] = {
    {kEast, {kTwo}},
    {kSouth, {kOne}},
    {kNorth, {kA}},                         // turns between 2D and 3D
    {kWest, {kOne | kTwo}},                 // the quick menu
    {kShoulderRight, {kA}},
    {kShoulderLeft, {.point = true}},       // the pointer on and off, only for a controller without a right stick
    {kTriggerLeft, {.shake = true}},
    {kTriggerRight, {.shake = true}},
    {kPadUp, {kUp}}, {kPadDown, {kDown}}, {kPadLeft, {kLeft}}, {kPadRight, {kRight}},
    {kSelect, {kMinus}},
    {kFastForward, {.fast = true}},
};

// The buttons on a touch screen. Places and sizes in heights of the screen: to the middle, from the left side (or, below 0,
// from the right one) and from the bottom. A finger may press several. Beside them it points at the picture.
constexpr struct { const char* label; float x, y, radius; Action action; } kTouchLayout[] = {
    {"\u25B2", 0.30f, 0.44f, 0.095f, {kUp}}, {"\u25BC", 0.30f, 0.16f, 0.095f, {kDown}},
    {"\u25C0", 0.16f, 0.30f, 0.095f, {kLeft}}, {"\u25B6", 0.44f, 0.30f, 0.095f, {kRight}},
    {"2", -0.18f, 0.20f, 0.10f, {kTwo}},
    {"1", -0.40f, 0.16f, 0.09f, {kOne}},
    {"1+2", -0.40f, 0.37f, 0.07f, {kOne | kTwo}},
    {"A", -0.18f, 0.44f, 0.09f, {kA}},
    {"B", -0.18f, 0.66f, 0.07f, {kB}},
    {"\u2248", -0.38f, 0.56f, 0.07f, {.shake = true}},
    {"\u2013", -0.16f, 0.90f, 0.06f, {kMinus}},
};

}  // namespace input
