#include "hardware.h"

#include "system/aside.h"
#include "system/devices.h"

uint8_t g_ppc_pipe[PPC_PIPE_SIZE];

namespace hardware {
namespace {
gx::Pipe* g_pipe = nullptr;
}

void connect(gx::Pipe* pipe) { g_pipe = pipe; }
gx::Pipe& pipe() { return *g_pipe; }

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
    default: return console::register_read(c, address, size);
    }
}

void ppc_hw_write(Cpu* c, uint32_t address, uint32_t v, uint32_t size) {
    hardware::flush_pipe(c);
    if (console::aside::running() && address >= 0xCC004000 && address >> 12 != 0xCC008) console::aside::leave("it gives a device an order");
    if (address >> 12 == 0xCC008) {
        const uint8_t bytes[] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
        return g_pipe->write(bytes + 4 - size, size);
    }
    switch (address) {
    case 0xCC000002: g_pipe->set_linked(v & 0x10); break;
    case 0xCC00300C: return g_pipe->set_base(v);
    case 0xCC003010: return g_pipe->set_end(v);
    case 0xCC003014: return g_pipe->set_position(v);
    }
    console::register_write(c, address, v, size);
}
