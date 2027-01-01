// SPDX-License-Identifier: MPL-2.0
#include "clock.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "../hardware.h"
#include "../runtime.h"
#include "aside.h"
#include "devices.h"
#include "interrupts.h"
#include "machine.h"
#include "threads.h"

namespace console {
namespace {

void (*g_handlers[(uint32_t)Event::Count])(Cpu*, uint64_t);

OwnEvent g_own;

ClockState& state() { return machine.clock; }

void aim(Cpu* c, uint64_t next) {
    next = std::min(next, g_own.at);
    constexpr uint64_t kFar = INT32_MAX / kWorkPerTick - 1;  // as far as the budget reaches; nothing is due then
    const uint64_t done = work_done(c);
    state().next = std::min(next, done / kWorkPerTick + kFar);
    c->budget = (int32_t)(state().next * kWorkPerTick - done);
}

uint64_t earliest() { return *std::min_element(std::begin(state().due), std::end(state().due)); }

}  // namespace

// The time in units of work since the start. It is what stays the same when the next event changes.
uint64_t work_done(const Cpu* c) { return state().next * kWorkPerTick - (int64_t)c->budget; }

void set_handler(Event event, void (*handler)(Cpu* c, uint64_t at)) { g_handlers[(uint32_t)event] = handler; }

void clock_start(Cpu* c) {
    std::fill(std::begin(state().due), std::end(state().due), kNever);
    state().next = 0;
    c->budget = 0;
}

uint64_t now(const Cpu* c) { return work_done(c) / kWorkPerTick; }

void look(Cpu* c, uint32_t ticks) { c->budget -= (int32_t)(ticks * kWorkPerTick); }

void schedule(Cpu* c, Event event, uint64_t at) {
    state().due[(uint32_t)event] = at;
    aim(c, earliest());
}

uint64_t due(Event event) { return state().due[(uint32_t)event]; }

void stop_soon(Cpu* c) { aim(c, now(c)); }

void set_own_event(Cpu* c, const OwnEvent& event) {
    g_own = event;
    aim(c, earliest());
}
const OwnEvent& own_event() { return g_own; }
void bring_back(const OwnEvent& event) { g_own = event; }

bool only_own_event(Cpu* c) {
    if (g_own.at > now(c) || state().next != g_own.at) return false;
    const OwnEvent event = std::exchange(g_own, {});
    if (!event.handler(c)) g_own = event;
    const uint64_t next = earliest();
    aim(c, next);
    return next > now(c);
}

void run_events(Cpu* c) {
    look_for_signals(c);
    for (;;) {
        const auto first = std::min_element(std::begin(state().due), std::end(state().due));
        const uint64_t at = *first;
        if (at > now(c)) return aim(c, at);
        *first = kNever;
        g_handlers[first - std::begin(state().due)](c, at);
    }
}

void skip_to_next(Cpu* c) {
    const uint64_t next = std::min(earliest(), g_own.at);
    if (next == kNever && aside::running()) aside::leave(c, "it waits for another thread");
    if (next == kNever) fatal("every thread waits, and nothing is going to happen");
    if (next <= now(c)) return;
    state().next = next;
    c->budget = 0;
}

}  // namespace console

uint64_t ppc_timebase(Cpu* c) {
    console::look(c, 4);
    return console::now(c) + console::machine.time_offset;
}

PPC_PRESERVE(preserve_most) void ppc_clock(Cpu* c) {
    hardware::flush_pipe(c);
    if (console::only_own_event(c)) return;
    console::run_events(c);
    console::take_interrupts(c);
    // Threads change at the start of a function. One that is in a loop without calls for so long waits for the other.
    if ((c->preempt & 1) && console::now(c) > console::machine.interrupts.change_wanted + console::machine.video.field_ticks) console::give_way(c, 0);
}
