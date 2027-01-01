// SPDX-License-Identifier: MPL-2.0
// The console's clock and what happens at a certain time. The clock is virtual: it moves on with the work the game's code
// does (Cpu::budget), a little with each look at the time or at a register, and to the next event when nothing runs. The
// same input therefore gives the same run, on every device and for compiled and interpreted code. One exception: a disc that
// answers later than disc_reader::g_until allows.
//
// All functions take the Cpu that runs now: its budget is the distance to the next event.
#pragma once
#include <cstdint>

#include "ppc.h"

namespace console {

constexpr uint64_t kTicksPerSecond = 60'750'000;  // the processor's time base
constexpr uint64_t kNever = ~0ull;

// How much work fits in a tick. The console does about 12 instructions in one. Ours does 16 times as many: the game shows
// every second picture only when a step is too long, and busy rooms would be with 4 times.
constexpr uint32_t kWorkPerTick = 192;

// Of two at the same time, the first comes first.
enum class Event : uint32_t { Retrace, SoundTransfer, SoundMail, Reply, Drawn, Timer, Count };

struct ClockState {
    uint64_t due[(uint32_t)Event::Count];
    uint64_t next;  // the earliest of them; time and work done since then are in the budget
};

void clock_start(Cpu* c);
// What an event does; `at` is when it was due, which may be a little earlier than now.
void set_handler(Event event, void (*handler)(Cpu* c, uint64_t at));

uint64_t now(const Cpu* c);
uint64_t work_done(const Cpu* c);  // the same in units of work, kWorkPerTick in a tick
void look(Cpu* c, uint32_t ticks);  // the clock moves on while the game looks at something
void schedule(Cpu* c, Event event, uint64_t at);  // kNever: not at all
uint64_t due(Event event);
void stop_soon(Cpu* c);  // ppc_clock is called at the next jump back

// An event of ours that the console knows nothing of: the game runs to the tick as without it. `handler` returns false if it cannot be
// now; then it is called again soon.
struct OwnEvent { uint64_t at = kNever; bool (*handler)(Cpu* c) = nullptr; };
void set_own_event(Cpu* c, const OwnEvent& event);
const OwnEvent& own_event();
void bring_back(const OwnEvent& event);  // with the machine of then
bool only_own_event(Cpu* c);  // the clock has to be looked after for that one alone, which is done now

void run_events(Cpu* c);   // all that are due
void skip_to_next(Cpu* c);  // nothing runs: the clock stands at the next event at once

}  // namespace console
