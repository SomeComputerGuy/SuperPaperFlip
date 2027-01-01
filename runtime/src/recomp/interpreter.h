// Runs the game's code instruction by instruction: functions that have no compiled code, code the game changed, and in
// tests everything. Each instruction is the function of ops.c that the compiled code is made of.
#pragma once
#include <cstdint>
#include <vector>

#include "ppc.h"
#include "source.h"

namespace recomp {

// Runs the function at `pc` until it returns, as its compiled code would: the registers are in `c`, and it can be continued
// at one of its calls (ppc_entry; the size it gives there is 0: unknown).
void interpret(Cpu* c, uint32_t pc);

// The natives of the program, for g_interpret_all; compiled code has them built in.
void set_natives(const std::vector<Native>& natives);
// The sites of the program, for all code that is interpreted.
void set_sites(const std::vector<Site>& sites);

// for tests: calls and jumps don't use the compiled code, but the natives. g_ppc_text_table still says where functions
// start, so that both ways check for a thread change at the same places.
extern bool g_interpret_all;
extern void (*g_before_instruction)(Cpu* c, uint32_t w, uint32_t pc);

}  // namespace recomp
