// SPDX-License-Identifier: MPL-2.0
// A save state, as far as the console goes: everything that is not the game's memory. A state is taken and loaded at the
// start of a function of the game (at_next_function), where its threads can be entered again.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "ppc.h"

namespace console {

// the game's memory: what a state holds beside this
struct MemoryRange { uint32_t address, size; };
extern const MemoryRange kStateMemory[3];

// Within the function given to at_next_function(), with its arguments. False: not possible at this moment, `why` says it.
bool save_state(Cpu* c, uint32_t function, std::vector<uint8_t>& out, std::string& why);
// Is it one of this program? Nothing has changed when it is not.
bool state_fits(const std::vector<uint8_t>& state, std::string& why);
// Likewise within such a function, when the memory is that of the state and state_fits(). The game goes on there. The
// player's save files stay as they are on the device.
[[noreturn]] void load_state(const std::vector<uint8_t>& state);

}  // namespace console
