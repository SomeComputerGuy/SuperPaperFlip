// SPDX-License-Identifier: MPL-2.0
// headless --drawn-again: whether the pictures between two steps (system/rate.h) leave anything in the console: its whole memory and all
// of its devices, before and after each n-th of them.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>

#include "guest_map.h"
#include "gx/pipe.h"
#include "hardware.h"
#include "runtime.h"
#include "system/aside.h"
#include "system/interrupts.h"
#include "system/machine.h"

namespace drawn_again {

constexpr struct { uint32_t at, size; } kMemory[] = {{guestmap::kTextBase, guestmap::kTextSize}, {guestmap::kMem2Base, guestmap::kMem2Size}, {guestmap::kLockedCache, guestmap::kLockedCacheSize}};
inline uint8_t* g_copy = nullptr;
inline std::unique_ptr<console::Machine> g_machine;
inline gx::Pipe::State g_pipe{};
inline uint32_t g_each = 0, g_pictures = 0, g_looked = 0, g_bad = 0;
inline std::map<uint32_t, uint32_t> g_found;  // address: times

inline void check(bool after) {
    if (!after) g_pictures++;
    if (g_pictures % g_each) return;
    if (!g_copy) g_copy = (uint8_t*)malloc(guestmap::kTextSize + guestmap::kMem2Size + guestmap::kLockedCacheSize), g_machine = std::make_unique<console::Machine>();
    uint8_t* copy = g_copy;
    bool bad = false;
    for (const auto& m : kMemory) {
        if (!after) memcpy(copy, ppc_ptr(m.at), m.size);
        else if (memcmp(copy, ppc_ptr(m.at), m.size))
            for (uint32_t i = 0; i < m.size; i += 4)
                if (memcmp(copy + i, ppc_ptr(m.at + i), 4)) g_found[m.at + i]++, bad = true;
        copy += m.size;
    }
    if (!after) memcpy((void*)g_machine.get(), &console::machine, sizeof console::machine), g_pipe = hardware::pipe().state();
    else {
        g_looked++;
        if (memcmp(g_machine.get(), &console::machine, sizeof console::machine)) g_found[0]++, bad = true;
        const gx::Pipe::State& p = hardware::pipe().state();
        if (p.position != g_pipe.position || p.wrapped != g_pipe.wrapped || p.held != g_pipe.held || p.linked != g_pipe.linked || p.base != g_pipe.base || p.end != g_pipe.end) g_found[4]++, bad = true;
        g_bad += bad;
    }
}
inline void begin(uint32_t each) { g_each = each, console::aside::g_check = check; }
inline void end() {
    const auto& c = console::aside::counts();
    if (c.times) printf("pictures between %llu, pages kept for each %.1f, %.1f of them when they were written, parts opened for the game %.1f\n", (unsigned long long)c.times, (double)c.pages / (double)c.times, (double)c.faults / (double)c.times, (double)c.opened / (double)c.times);
    if (!g_each) return;
    printf("looked after %u of %u: %u with something changed\n", g_looked, g_pictures, g_bad);
    uint32_t n = 0;
    for (const auto& [at, times] : g_found)
        if (n++ < 60) printf("  changed %08X: %u times\n", at, times);
}

}  // namespace drawn_again
