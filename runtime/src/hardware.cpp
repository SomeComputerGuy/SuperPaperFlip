#include "hardware.h"

#include "runtime.h"

uint8_t g_ppc_pipe[PPC_PIPE_SIZE];

namespace hardware {
namespace {
gx::Pipe* g_pipe = nullptr;
}

void connect(gx::Pipe* pipe) { g_pipe = pipe; }

}  // namespace hardware

using hardware::g_pipe;

PPC_PRESERVE(preserve_most) uint32_t ppc_pipe_flush(uint32_t used) {
    g_pipe->write(g_ppc_pipe, used);
    return 0;
}

uint32_t ppc_hw_read(Cpu* c, uint32_t address, uint32_t size) {
    hardware::flush_pipe(c);
    switch (address) {
    case 0xCC00300C: return g_pipe->base();
    case 0xCC003010: return g_pipe->end();
    case 0xCC003014: return g_pipe->position();
    default: fatal("the game reads %u bytes of the unknown register %08X", size, address);
    }
}

void ppc_hw_write(Cpu* c, uint32_t address, uint32_t v, uint32_t size) {
    hardware::flush_pipe(c);
    if (address >> 12 == 0xCC008) {
        const uint8_t bytes[] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
        return g_pipe->write(bytes + 4 - size, size);
    }
    switch (address) {
    case 0xCC000002: return g_pipe->set_linked(v & 0x10);
    case 0xCC00300C: return g_pipe->set_base(v);
    case 0xCC003010: return g_pipe->set_end(v);
    case 0xCC003014: return g_pipe->set_position(v);
    default: fatal("the game writes %X to the unknown register %08X (%u bytes)", v, address, size);
    }
}
