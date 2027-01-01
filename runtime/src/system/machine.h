// SPDX-License-Identifier: MPL-2.0
// Everything the console below the game knows, beside the guest memory, the threads (threads.cpp) and the files of its
// memory (nand.cpp): plain values without pointers, so that a save state can hold them.
#pragma once
#include <cstdint>
#include <type_traits>

#include "clock.h"
#include "devices.h"
#include "interrupts.h"
#include "ios.h"
#include "ppc.h"
#include "remote.h"

namespace console {

// what the game's library keeps at fixed places of low memory
constexpr uint32_t kCurrentContext = 0x800000D4, kCurrentThread = 0x800000E4, kSystemTimeOffset = 0x800030D8;

// where this program has the functions and variables we use (natives.cpp)
struct Addresses {
    uint32_t interrupt_handler, timer_handler;  // functions
    uint32_t alarms;            // the alarm that is due first
    uint32_t scheduler_off;     // how many times the change of threads is forbidden
    uint32_t changed;           // a thread has become ready
    uint32_t ready_priorities;  // a bit for each priority with threads that are ready, 0 the highest bit
    uint32_t ready_queues;      // first and last thread for each of the 32 priorities
    uint32_t idle_context;      // the current context while nothing runs
    uint32_t switch_callback;
};

struct Machine {
    Addresses addresses;
    ClockState clock;
    uint64_t time_offset;      // the time base less the clock
    uint64_t timer_end;        // the time base at which the processor's timer (DEC) is zero
    uint32_t special[1024];    // the processor's special registers that do nothing but keep their value
    InterruptState interrupts;
    VideoState video;
    SoundState sound;
    GraphicsState graphics;
    PeripheralState peripherals;
    IosState ios;
    RemoteState remote;
};
static_assert(std::is_trivially_copyable_v<Machine>);
extern Machine machine;

// Calls the function of the game at `address` with the registers in `c`.
void call_game(Cpu* c, uint32_t address);
uint32_t nested_calls();  // how many of these run on this host thread
void set_nested_calls(uint32_t calls);

}  // namespace console
