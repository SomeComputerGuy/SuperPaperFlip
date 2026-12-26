// Runs the game's code instruction by instruction: functions that have no compiled code, code the game changed, and in
// tests everything. Each instruction is the function of ops.c that the compiled code is made of.
#pragma once
#include <cstdint>

#include "ppc.h"

namespace recomp {

// Runs the function at `pc` until it returns, as its compiled code would: the registers are in `c`, and it can be continued
// at one of its calls (ppc_entry; the size it gives there is 0: unknown).
void interpret(Cpu* c, uint32_t pc);

// for tests: calls and jumps don't use the compiled code
extern bool g_interpret_all;

}  // namespace recomp
