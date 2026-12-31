// SPDX-License-Identifier: MPL-2.0
// Which button, key, mouse button and place on a touch screen does what. This is the one place to change it.
#pragma once
#include <cstdint>

#include "controls.h"

namespace input {

// By place, the same on every controller: jump and "yes" on the right button, the Pixl's ability and "no" on the lower one,
// as 2 and 1 lie beside each other on the Remote. The upper one turns, and so does the right
// shoulder. Shaking lies on the triggers, away from the thumb that jumps. The left stick is the directional pad, the right stick
// moves the pointer. The Remote's B is not here: the game's manual has no use for it. On Android the app's options have the place of "+"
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
    {kStart, {kPlus}},
    {kSelect, {kMinus}},
};

// Keys by their place, as USB keyboards (and SDL_Scancode) number them. The mouse points while its left button is down.
constexpr struct { uint16_t key; Action action; } kKeyLayout[] = {
    {82, {kUp}}, {81, {kDown}}, {80, {kLeft}}, {79, {kRight}},  // arrows
    {26, {kUp}}, {22, {kDown}}, {4, {kLeft}}, {7, {kRight}},    // W S A D
    {44, {kTwo}}, {14, {kTwo}},                                 // space, K
    {13, {kOne}},                                               // J
    {15, {kOne | kTwo}},                                        // L
    {9, {kA}}, {12, {kA}},                                      // F, I
    {24, {kB}},                                                 // U
    {21, {.shake = true}},                                      // R
    {20, {.point = true}},                                      // Q
    {40, {kPlus}}, {88, {kPlus}},                               // enter, enter of the number pad
    {42, {kMinus}},                                             // backspace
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
