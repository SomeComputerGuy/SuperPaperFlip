// SPDX-License-Identifier: MPL-2.0
// Interrupts: which ones the devices ask for, and calling the game's handlers.
//
// A handler runs to its end on the host thread of the code it interrupts, with registers and a guest stack of its own. If
// it makes a more urgent thread ready, the interrupted thread gives way at its next function (threads.cpp).
#pragma once
#include <cstdint>

#include "ppc.h"

namespace console {

// the processor interface's causes, by bit
enum class Line : uint32_t { Serial = 3, Expansion = 4, Streaming = 5, Sound = 6, Video = 8, Token = 9, Drawn = 10, System = 14 };

struct InterruptState {
    uint32_t cause, mask;  // registers CC003000 and CC003004
    uint32_t timer;        // the processor's own timer (DEC) has run out and nobody has looked yet
    uint32_t in_handler;
    uint64_t change_wanted;  // since when a more urgent thread waits for the interrupted one to give way
};

void set_line(Cpu* c, Line line, bool on);
void set_mask(Cpu* c, uint32_t mask);
void timer_ran_out(Cpu* c);
void interrupts_loaded();  // the machine is one from a save state

// Calls the handlers of what waits, if the code that uses `c` lets interrupts through.
void take_interrupts(Cpu* c);
void nobody_interrupted();  // the handler that ran does not go on
// The code that an interrupt handler has interrupted; nullptr: no handler runs.
Cpu* interrupted();

}  // namespace console
