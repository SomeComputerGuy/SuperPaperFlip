// SPDX-License-Identifier: MPL-2.0
#include "interrupts.h"

#include "../hardware.h"
#include "boot.h"
#include "clock.h"
#include "machine.h"
#include "threads.h"
#include "trace.h"

volatile uint32_t g_ppc_waiting = 0;

namespace console {
namespace {

Cpu g_handler;                  // the registers of the handler that runs; nothing in them outlives it
Cpu* g_interrupted = nullptr;

InterruptState& state() { return machine.interrupts; }

void update(Cpu* c) {
    interrupts_loaded();
    if (g_ppc_waiting) stop_soon(c);
}

// The game's own functions pick the handler and call it. They end by loading the interrupted code's registers
// (OSLoadContext), which here only returns: natives.cpp.
void call_handler(Cpu* c, uint32_t function, uint32_t exception) {
    g_interrupted = c;
    state().in_handler = 1;
    Cpu* h = &g_handler;
    *h = Cpu();
    h->r[1] = kHandlerStackTop - 16;
    h->r[2] = c->r[2], h->r[13] = c->r[13];
    h->r[3] = exception;
    h->r[4] = ld32(kCurrentContext);
    for (int i = 0; i < 8; i++) h->gqr[i] = c->gqr[i];
    h->msr = c->msr & ~PPC_MSR_EE;
    h->budget = c->budget;
    call_game(h, function);
    hardware::flush_pipe(h);
    c->budget = h->budget;
    state().in_handler = 0;
    g_interrupted = nullptr;
}

// The game keeps its alarms in a list, the next one first. Its handler has only something to do when that one is due;
// otherwise the timer is set again here.
void timer_interrupt(Cpu* c) {
    state().timer = 0;
    const uint32_t alarm = ld32(machine.addresses.alarms);
    const uint64_t at = alarm ? ld64(alarm + 8) : 0, time = now(c) + machine.time_offset + ld64(kSystemTimeOffset);
    if (!alarm) return;
    if (at > time) return schedule(c, Event::Timer, now(c) + (at - time));
    trace(c, "timer", alarm);
    call_handler(c, machine.addresses.timer_handler, 8);
}

}  // namespace

void set_line(Cpu* c, Line line, bool on) {
    const uint32_t bit = 1u << (uint32_t)line;
    if (!(state().cause & bit) == !on) return;
    state().cause ^= bit;
    update(c);
}

void set_mask(Cpu* c, uint32_t mask) {
    state().mask = mask;
    update(c);
}

void interrupts_loaded() { g_ppc_waiting = (state().cause & state().mask) || state().timer; }

void timer_ran_out(Cpu* c) {
    state().timer = 1;
    update(c);
}

void take_interrupts(Cpu* c) {
    // while a handler runs the next one waits: it would need another stack, and no handler waits for another
    if (g_interrupted || !(c->msr & PPC_MSR_EE)) return;
    while (g_ppc_waiting) {
        const uint64_t before = work_done(c);
        const uint32_t cause = state().cause & state().mask;
        if (cause) {
            trace(c, "interrupt", cause & -cause);
            call_handler(c, machine.addresses.interrupt_handler, 4);
        } else {
            timer_interrupt(c);
        }
        away() += work_done(c) - before;
        update(c);
        run_events(c);
    }
}

Cpu* interrupted() { return g_interrupted; }

}  // namespace console

PPC_PRESERVE(preserve_most) void ppc_interrupt(Cpu* c) {
    hardware::flush_pipe(c);
    console::take_interrupts(c);
}
