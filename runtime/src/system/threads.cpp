// SPDX-License-Identifier: MPL-2.0
// Follows runtime/os/threads.cpp of The Conduit Recomp (MIT, licenses/LICENSE-conduit.txt; commit 2e6561533af1), with host
// threads in place of fibers.
#include "threads.h"

#include <setjmp.h>

#include <map>
#include <semaphore>

#include "../deep_thread.h"
#include "../hardware.h"
#include "../runtime.h"
#include "clock.h"
#include "interrupts.h"
#include "machine.h"
#include "trace.h"

namespace console {
namespace {

// the game's OSThread: its registers (OSContext) come first
constexpr uint32_t kCr = 0x80, kLr = 0x84, kCtr = 0x88, kXer = 0x8C, kFpr = 0x90, kFpscr = 0x194, kPc = 0x198, kMsr = 0x19C, kSaved = 0x1A2, kGqr = 0x1A4,
                   kPaired = 0x1C8, kState = 0x2C8, kPriority = 0x2D0, kQueue = 0x2DC, kNext = 0x2E0, kPrevious = 0x2E4;
enum State : uint16_t { Exited = 0, Ready = 1, Running = 2, Waiting = 4, Moribund = 8 };

struct GuestThread {
    Cpu cpu{};
    std::binary_semaphore turn{0};
    uint32_t pc = 0, stack = 0;  // what it left in its OSContext; other values there: the game has made a new thread of it
    bool over = false;           // nobody will go on with it
    jmp_buf end;
    uint32_t entry = 0;          // of the first thread
    void (*prepare)(Cpu*) = nullptr;
};
std::map<uint32_t, GuestThread*> g_threads;  // by the address of the OSThread; the ones that exist on the host
GuestThread* g_running = nullptr;

void save(const Cpu* c, uint32_t t) {
    for (uint32_t i = 0; i < 32; i++) {
        st32(t + 4 * i, c->r[i]);
        stf64(t + kFpr + 8 * i, c->f[i].ps0);
        stf64(t + kPaired + 8 * i, c->f[i].ps1);
    }
    st32(t + 4 * 3, 1);  // the game's OSSaveContext returns 1 to a thread that goes on
    st32(t + kCr, ppc_mfcr(c)), st32(t + kLr, c->lr), st32(t + kCtr, c->ctr), st32(t + kXer, ppc_mfxer(c)), st32(t + kFpscr, c->fpscr);
    st32(t + kPc, c->lr), st32(t + kMsr, c->msr);
    for (uint32_t i = 0; i < 8; i++) st32(t + kGqr + 4 * i, c->gqr[i]);
}

void load(Cpu* c, uint32_t t) {
    for (uint32_t i = 0; i < 32; i++) {
        c->r[i] = ld32(t + 4 * i);
        c->f[i].ps0 = ldf64(t + kFpr + 8 * i);
        c->f[i].ps1 = ldf64(t + kPaired + 8 * i);
    }
    ppc_mtcrf(c, 0xFF, ld32(t + kCr));
    ppc_mtxer(c, ld32(t + kXer));
    c->lr = ld32(t + kLr), c->ctr = ld32(t + kCtr), c->fpscr = ld32(t + kFpscr), c->msr = ld32(t + kMsr);
    for (uint32_t i = 0; i < 8; i++) c->gqr[i] = ld32(t + kGqr + 4 * i);
}

void run(GuestThread* thread, uint32_t t) {
    if (!setjmp(thread->end)) {
        if (!thread->entry) {
            thread->turn.acquire();
            if (thread->over) longjmp(thread->end, 1);
            Cpu* c = &thread->cpu;
            load(c, t);
            // c->budget is the one the thread before has passed on
            const uint32_t after = c->lr;  // OSExitThread
            call_game(c, ld32(t + kPc));
            call_game(c, after);
        } else {
            thread->prepare(&thread->cpu);
            call_game(&thread->cpu, thread->entry);
        }
        fatal("a thread of the game (%08X) ran past its end", t);
    }
    delete thread;
}

GuestThread* host_thread(uint32_t t) {
    const auto it = g_threads.find(t);
    if (it != g_threads.end()) {
        if (ld32(t + kPc) == it->second->pc && ld32(t + 4) == it->second->stack) return it->second;
        // The game has ended that thread from outside and uses its OSThread again.
        it->second->over = true;
        it->second->turn.release();
        g_threads.erase(it);
    }
    auto* thread = new GuestThread;
    g_threads[t] = thread;
    pthread_detach(platform::deep_thread([thread, t] { run(thread, t); }));
    return thread;
}

// Goes on with the thread `t` and returns when the one that calls this has its turn again.
void change_to(Cpu* c, uint32_t t) {
    trace(c, "thread", t);
    GuestThread *me = g_running, *next = host_thread(t);
    next->cpu.budget = c->budget;
    next->cpu.preempt = 0;
    g_running = next;
    next->turn.release();
    if (!me->over) me->turn.acquire();
    if (me->over) longjmp(me->end, 1);
}

// No thread is ready: the clock goes on from event to event until an interrupt handler makes one ready.
void wait_for_thread(Cpu* c) {
    const uint32_t msr = c->msr;
    c->msr |= PPC_MSR_EE;
    while (!ld32(machine.addresses.ready_priorities)) {
        skip_to_next(c);
        run_events(c);
        take_interrupts(c);
    }
    c->msr = msr;
}

void set_current_context(uint32_t context) {
    st32(kCurrentContext, context);
    st32(kCurrentContext - 0x14, context & 0x3FFFFFFF);  // its physical address
}

void tell_callback(Cpu* c, uint32_t from, uint32_t to) {
    const uint32_t callback = ld32(machine.addresses.switch_callback);
    if (!callback || ld32(callback) == 0x4E800020) return;  // the library's own does nothing
    c->r[3] = from, c->r[4] = to;
    const uint32_t lr = c->lr;
    call_game(c, callback);
    c->lr = lr;
}

}  // namespace

void start_first_thread(uint32_t entry, void (*prepare)(Cpu* c)) {
    auto* thread = new GuestThread;
    thread->entry = entry, thread->prepare = prepare;
    g_running = thread;
    pthread_detach(platform::deep_thread([thread] { run(thread, 0); }));
}

void select_thread(Cpu* c) {
    const Addresses& at = machine.addresses;
    const bool yield = c->r[3] != 0;
    c->r[3] = 0;
    if ((int32_t)ld32(at.scheduler_off) > 0) return;
    const uint32_t from = ld32(kCurrentThread);
    if (ld32(kCurrentContext) != from) return;  // an interrupt handler with a context of its own
    const auto better = [&] { return __builtin_clzll((uint64_t)ld32(at.ready_priorities) << 32 | 0x80000000) < (int)ld32(from + kPriority); };
    if (Cpu* below = interrupted()) {
        // A handler ends with this call when it has made a thread ready. The interrupted one changes to it at its next function.
        if (!from || ld16(from + kState) != Running || better()) {
            if (!below->preempt) machine.interrupts.change_wanted = now(c);
            below->preempt = 1;
        }
        return;
    }
    hardware::flush_pipe(c);
    look_for_signals(c);
    if (from) {
        if (ld16(from + kState) == Running) {
            if (!yield && !better()) return;
            // behind the others of its priority
            const uint32_t priority = ld32(from + kPriority), queue = at.ready_queues + 8 * priority, last = ld32(queue + 4);
            st16(from + kState, Ready);
            st32(from + kQueue, queue);
            st32(last ? last + kNext : queue, from);
            st32(from + kPrevious, last);
            st32(from + kNext, 0);
            st32(queue + 4, from);
            st32(at.ready_priorities, ld32(at.ready_priorities) | 0x80000000u >> priority);
            st32(at.changed, 1);
        }
        g_threads[from] = g_running;
        save(c, from);
        const uint16_t s = ld16(from + kState);
        if (s == Exited || s == Moribund) g_running->over = true, g_threads.erase(from);
        g_running->pc = ld32(from + kPc), g_running->stack = ld32(from + 4);
    }
    if (!ld32(at.ready_priorities)) {
        tell_callback(c, from, 0);
        st32(kCurrentThread, 0);
        set_current_context(at.idle_context);
        wait_for_thread(c);
    }
    st32(at.changed, 0);
    const uint32_t bits = ld32(at.ready_priorities), priority = (uint32_t)__builtin_clz(bits), queue = at.ready_queues + 8 * priority;
    const uint32_t next = ld32(queue), after = ld32(next + kNext);
    st32(after ? after + kPrevious : queue + 4, 0);
    st32(queue, after);
    if (!after) st32(at.ready_priorities, bits & ~(0x80000000u >> priority));
    st32(next + kQueue, 0);
    st16(next + kState, Running);
    tell_callback(c, ld32(kCurrentThread), next);
    st32(kCurrentThread, next);
    set_current_context(next);
    if (next != from || g_running->over) change_to(c, next);
    c->preempt = 0;
    c->r[3] = 0;
}

void give_way(Cpu* c) {
    if (interrupted() || !(c->msr & PPC_MSR_EE) || (int32_t)ld32(machine.addresses.scheduler_off) > 0) return;  // later
    hardware::flush_pipe(c);
    c->preempt = 0;
    const Cpu before = *c;  // the function that runs does not know of this call
    c->r[3] = 0;
    c->msr &= ~PPC_MSR_EE;
    select_thread(c);
    const int32_t budget = c->budget;
    *c = before;
    c->budget = budget;
    take_interrupts(c);
}

}  // namespace console

// The start of a function while c->preempt is set: an interrupt handler has made a more urgent thread ready.
PPC_PRESERVE(preserve_most) uint32_t ppc_entry(Cpu* c, uint32_t, uint32_t) {
    console::give_way(c);
    return 0;
}
void ppc_resume_failed(Cpu*) { fatal("a thread of the game cannot go on where it was"); }
