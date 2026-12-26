// SPDX-License-Identifier: MPL-2.0
// No memory cards, no GameCube controllers. What the game does with them, with the memory interface and with the drive's
// own registers has no effect here, except that it gets its answers.
#include <cstring>

#include "../runtime.h"
#include "devices.h"
#include "interrupts.h"
#include "machine.h"

namespace console {
namespace {

PeripheralState& state() { return machine.peripherals; }

// Three channels with five registers each: status, address and length of a transfer, control, data of a short transfer.
enum { Status, Address, Length, Control, Data };
constexpr uint32_t kReported = 0x80A, kTransferred = 0x8;
constexpr uint32_t kReadClock = 0x20000000;

void update_expansion(Cpu* c) {
    bool on = false;
    for (const auto& r : state().expansion) on |= (r[Status] & 3) == 3 || (r[Status] & 12) == 12 || (r[Status] & 0xC00) == 0xC00;
    set_line(c, Line::Expansion, on);
}

void expansion_write(Cpu* c, uint32_t at, uint32_t v) {
    PeripheralState& s = state();
    const uint32_t channel = at / 20;
    uint32_t* r = s.expansion[channel];
    switch (at % 20 / 4) {
    case Status: r[Status] = (r[Status] & kReported & ~v) | (v & ~kReported); break;
    case Control: {
        r[Control] = v & ~1u;
        if (!(v & 1)) break;
        // Transfers are over at once. The console's clock is the only thing that answers; everything else reads as zero.
        const bool write = v >> 2 & 3, all = v & 2;
        if (write && !all) s.expansion_command = r[Data];
        else if (!write && !all) r[Data] = channel == 0 && s.expansion_command == kReadClock ? s.clock_start + (uint32_t)(now(c) / kTicksPerSecond) : 0;
        else if (!write) memset(ppc_ptr(0x80000000 | (r[Address] & 0x3FFFFFE0)), 0, r[Length] & 0x3FFFFE0);
        r[Status] |= kTransferred;
        break;
    }
    default: r[at % 20 / 4] = v;
    }
    update_expansion(c);
}

constexpr uint32_t kPortControl = 0x34 / 4, kPortStatus = 0x38 / 4;

void ports_write(Cpu* c, uint32_t at, uint32_t v) {
    uint32_t* r = state().ports;
    switch (at / 4) {
    case kPortControl:
        r[kPortControl] = (r[kPortControl] & 0x80000000 & ~v) | (v & 0x7FFFFFFE);
        if (v & 1) r[kPortControl] |= 0xA0000000, r[kPortStatus] |= 0x08080808;  // done: nothing is plugged in
        break;
    case kPortStatus: r[kPortStatus] &= ~v; break;
    default: r[at / 4] = v;
    }
    set_line(c, Line::Serial, (r[kPortControl] & 0xC0000000) == 0xC0000000 || (r[kPortControl] & 0x18000000) == 0x18000000);
}

}  // namespace

uint32_t peripherals_read(Cpu*, uint32_t address, uint32_t size) {
    const uint32_t at = address & 0xFFFF;
    if (address >> 12 == 0xCC004) return state().memory.read(at & 0xFFF, size);
    if (at < 0x400) return state().system.read(at, size);
    if (at >> 8 == 0x60) return state().drive.read(at & 0xFF, size);
    if (size != 4) fatal("the game reads %u bytes of register %08X", size, address);
    return at >> 8 == 0x64 ? state().ports[(at & 0xFF) / 4] : state().expansion[(at - 0x6800) / 20][(at - 0x6800) % 20 / 4];
}

void peripherals_write(Cpu* c, uint32_t address, uint32_t v, uint32_t size) {
    const uint32_t at = address & 0xFFFF;
    if (address >> 12 == 0xCC004) return state().memory.write(at & 0xFFF, v, size);
    if (at < 0x400) return state().system.write(at, v, size);
    if (at >> 8 == 0x60) return state().drive.write(at & 0xFF, v, size);
    if (size != 4) fatal("the game writes %u bytes to register %08X", size, address);
    if (at >> 8 == 0x64) return ports_write(c, at & 0xFF, v);
    expansion_write(c, at - 0x6800, v);
}

}  // namespace console
