// The console's registers: what the compiled code and the interpreter call for addresses from 0xCC000000 to 0xCDFFFFFF
// (ppc_hw_read, ppc_hw_write, ppc_pipe_flush in ppc.h).
#pragma once
#include <cstdint>

#include "gx/pipe.h"
#include "ppc.h"

namespace hardware {

void connect(gx::Pipe* pipe);
gx::Pipe& pipe();

constexpr bool is_register(uint32_t address) { return address >> 25 == 0xCC >> 1; }

// What the function that uses `c` has written to the pipe goes on its way. Everything that runs guest code or waits
// on the game thread calls this before and after: another thread, an interrupt handler.
inline void flush_pipe(Cpu* c) {
    if (c->pipe) c->pipe = ppc_pipe_flush(c->pipe);
}

}  // namespace hardware
