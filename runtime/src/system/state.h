// SPDX-License-Identifier: MPL-2.0
// A save state, as far as the console goes: everything that is not the game's memory. A state is taken and loaded at the
// start of a function of the game (at_next_function), where its threads can be entered again.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "../gx/pipe.h"
#include "ppc.h"

namespace console {

struct Machine;

// the game's memory: what a state holds beside this
struct MemoryRange { uint32_t address, size; };
extern const MemoryRange kStateMemory[3];

// Within the function given to at_next_function(), with its arguments. False: not possible at this moment, `why` says it.
bool save_state(Cpu* c, uint32_t function, std::vector<uint8_t>& out, std::string& why);
// Is it one of this program? Nothing has changed when it is not.
bool state_fits(const std::vector<uint8_t>& state, std::string& why);
bool counts_fit(const Machine& machine, const gx::Pipe::State& pipe);
// Likewise within such a function, after state_fits(); `memory` puts the state's memory into place. The game goes on there.
// The player's save files stay as they are on the device. It leaves by a jump: the caller's objects never end.
[[noreturn]] void load_state(const std::vector<uint8_t>& state, void (*memory)());

// What draws the pictures has a part of its own in a state (live.cpp); without: the state cannot be shown.
struct GraphicsPart {
    bool (*save)(std::vector<uint8_t>& out, std::string& why);
    bool (*fits)(const std::vector<uint8_t>& part);
    void (*load)(const std::vector<uint8_t>& part, void (*memory)());
};
extern GraphicsPart g_graphics_part;

}  // namespace console
