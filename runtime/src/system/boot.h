// SPDX-License-Identifier: MPL-2.0
// The console's memory as the disc's loader leaves it when the program starts.
#pragma once
#include <cstdint>
#include <string>

#include "../disc/partition.h"
#include "../recomp/program.h"
#include "settings.h"

namespace console {

// Interrupt handlers have a stack of their own at the end of MEM1, which the game's memory ends before (interrupts.cpp).
constexpr uint32_t kHandlerStackTop = 0x81800000, kHandlerStackSize = 0x4000;

// Fills the memory, which has to be zero: the main program, the disc's header and file table, and the values the loader
// and the console's system leave for the game. false and `err`: not a disc of this game
bool load_start_state(const recomp::Program& program, disc::Partition& disc, std::string& err);

}  // namespace console
