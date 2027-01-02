// SPDX-License-Identifier: MPL-2.0
// Which button and which place on a touch screen does what. Which key: desktop/pad_map.cpp.
#pragma once
#include <cstdint>

#include "controls.h"

namespace input {

// Jump and "yes" on A, the Pixl's ability and "no" on B, which lie beside each other like 2 and 1 on the Remote (kEast and kSouth:
// their places on Nintendo's controllers). X turns, and so does the right shoulder. Shaking lies on the triggers, away from the thumb that jumps. The left stick is the directional pad, the right stick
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
    {"A", -0.15f, 0.30f, 0.09f, {kTwo}},
    {"B", -0.30f, 0.15f, 0.09f, {kOne}},
    {"X", -0.30f, 0.45f, 0.09f, {kA}},
    {"Y", -0.45f, 0.30f, 0.09f, {kOne | kTwo}},
    {"L", 0.10f, 0.90f, 0.07f, {}},
    {"R", -0.10f, 0.90f, 0.07f, {kA}},
    {"\u2248", -0.12f, 0.61f, 0.07f, {.shake = true}},
    {"\u2013", 0.25f, 0.93f, 0.05f, {kMinus}},
    {"+", -0.25f, 0.93f, 0.05f, {}},
};

}  // namespace input
