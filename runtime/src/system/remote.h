// SPDX-License-Identifier: MPL-2.0
// The libraries that talk to Wii Remotes (WPAD, KPAD), replaced as far as the game calls them. One Remote is there all
// the time, without anything plugged in. The game asks once in each of its steps (KPADRead).
#pragma once
#include <cstdint>
#include <vector>

#include "../input/remote.h"
#include "ppc.h"

namespace console {

struct RemoteState {
    uint64_t sampled;        // the library takes 200 samples a second; how many so far
    uint32_t held;           // buttons, in the last report
    uint32_t repeat_time, repeat_next, repeat_delay, repeat_pulse;  // of a button that stays pressed, in samples
    float radius, sensitivity;  // changes of the acceleration that are smaller than the radius are smoothed
    float acceleration[3], change, upright[2];
    float x, y;              // where it pointed last
    bool points, sees;       // it points at the picture; the game wants to know (KPADEnableDPD)
    bool shake_held;
    uint64_t shaken;         // the sample with which the last shake began, plus 1; 0: none
    bool motor;
};

// Who holds the Remote: asked once in each step of the game, with the console's time. nullptr: it lies there.
extern input::Remote (*g_player)(uint64_t time);
// Called before it, at the start of each step: everything of the step before has happened, in all states of the game.
extern void (*g_on_step)();
// The Remote's motor goes on or off. nullptr: nobody feels it.
extern void (*g_on_motor)(bool on);

// How the left stick was held in the game's last step, for walking in every direction (mods.h).
extern float g_stick[2];

void remote_start();

struct RemoteFunction { const char* name; PpcFunc run; };
extern const std::vector<RemoteFunction> kRemoteFunctions;  // all others of WPAD and KPAD do nothing and return 0

}  // namespace console
