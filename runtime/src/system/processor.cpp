// SPDX-License-Identifier: MPL-2.0
// What compiled code and the interpreter ask for beside the hardware registers: the processor's special registers, and
// the ends they cannot go on from.
#include <cstring>

#include "../guest_map.h"
#include "../hardware.h"
#include "../runtime.h"
#include "clock.h"
#include "machine.h"

using namespace console;

namespace {
constexpr uint32_t kTimer = 22, kTimeLow = 284, kTimeHigh = 285, kVersion = 287, kPipeAddress = 921, kCopyHigh = 922, kCopyLow = 923, kL2Control = 1017;

// between the memory and the locked cache, in lines of 32 bytes; done at once
void copy_locked_cache(uint32_t high, uint32_t low) {
    const uint32_t lines = (high & 0x1F) << 2 | (low >> 2 & 3), size = 32 * (lines ? lines : 128);
    const uint32_t memory = (high & ~0x1Fu) | 0x80000000, cache = low & ~0x1Fu;
    if (cache < guestmap::kLockedCache || cache + size > guestmap::kLockedCache + guestmap::kLockedCacheSize) fatal("the game copies to the wrong place of the locked cache: %08X", cache);
    if (low & 0x10) memcpy(ppc_ptr(cache), ppc_ptr(memory), size);
    else memcpy(ppc_ptr(memory), ppc_ptr(cache), size);
}
}  // namespace

uint32_t ppc_mfspr(Cpu* c, uint32_t spr, uint32_t) {
    switch (spr) {
    case kTimer: return (uint32_t)(machine.timer_end - ppc_timebase(c));
    case kVersion: return 0x00087102;
    case kPipeAddress: case kL2Control: return machine.special[spr] & ~1u;  // nothing in the pipe; the cache is ready
    default: return machine.special[spr & 1023];
    }
}

void ppc_mtspr(Cpu* c, uint32_t spr, uint32_t v, uint32_t) {
    switch (spr) {
    case kTimer:
        // counts down and reports when it falls below zero; a value below zero does so at once
        machine.timer_end = ppc_timebase(c) + (int32_t)v;
        return schedule(c, Event::Timer, (int32_t)v < 0 ? now(c) : now(c) + v);
    case kTimeLow: case kTimeHigh: {
        const uint64_t time = ppc_timebase(c), set = spr == kTimeLow ? (time >> 32 << 32) | v : (uint64_t)v << 32 | (uint32_t)time;
        machine.time_offset += set - time;
        return;
    }
    case kCopyLow:
        machine.special[spr] = v & ~2u;
        if (v & 2) copy_locked_cache(machine.special[kCopyHigh], v);
        return;
    default: machine.special[spr & 1023] = v;
    }
}

void ppc_trap(Cpu*, uint32_t addr) { fatal("the game stops itself at %08X", addr); }
void ppc_unimplemented(Cpu*, uint32_t addr, uint32_t insn) { fatal("unknown instruction %08X at %08X", insn, addr); }
void ppc_undef_call(Cpu*, uint32_t addr) { fatal("the game calls a function that does not exist, at %08X", addr); }
extern "C" void hle_unimplemented(Cpu*, const char* lib, const char* name) { fatal("the game calls %s %s, which does not exist", lib, name); }
