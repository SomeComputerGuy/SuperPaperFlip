// SPDX-License-Identifier: MPL-2.0
// Runs functions of the game of which nothing stays: afterwards its memory, the console's devices and clock, its threads and the
// graphics chip's registers are exactly as they were. The console's time stands still meanwhile, and no interrupt and no other thread
// comes, but for the reports of the graphics chip that these functions wait for.
//
// Memory: each page that is written is kept before its first change. The processor tells of it, so that no way to write is missed,
// whoever does it, and the code of the game needs nothing for it.
#pragma once
#include <cstdint>

#include "ppc.h"

namespace console::aside {

// `what` gets the registers `as`, those of the game's thread `thread`. False: it could not be run, or it went where this cannot follow
// (leave()); nothing stays of that either.
bool run(Cpu* c, const Cpu& as, uint32_t thread, void (*what)(Cpu*));
bool running();
[[noreturn]] void leave(Cpu* c, const char* why);  // out of `what`
const char* why();                         // the last one

void no_more();                            // for now: writing memory costs nothing again

// On the graphics thread: these bytes belong to what was there before, and stay.
void stays(uint32_t address, const uint8_t* bytes, uint32_t size);

// for tests: called before (false) and after (true) each time
extern void (*g_check)(bool after);
struct Counts { uint64_t times, pages, faults, opened; };  // opened: the game wrote where it seldom does
const Counts& counts();

}  // namespace console::aside
