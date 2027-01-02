// SPDX-License-Identifier: MPL-2.0
// Follows runtime/os/threads.cpp of The Conduit Recomp (MIT, licenses/LICENSE-conduit.txt; commit 2e6561533af1), with host
// threads in place of fibers.
#include "threads.h"

#include <setjmp.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <mutex>
#include <semaphore>
#include <type_traits>
#include <utility>

#include "../deep_thread.h"
#include "../guest_map.h"
#include "../hardware.h"
#include "../platform.h"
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

constexpr uint32_t kInSelect = 0, kInLoop = 1;
// Cpu::preempt: why functions call ppc_entry
constexpr uint32_t kGiveWay = 1, kAtFunction = 2;
struct GuestThread {
    Cpu cpu{};
    std::binary_semaphore turn{0};
    uint32_t pc = 0, stack = 0;  // what it left in its OSContext; other values there: the game has made a new thread of it
    bool over = false;           // nobody will go on with it
    // where it waits, for a save state: at the start of this function; kInSelect: in SelectThread; kInLoop: a state cannot
    // hold that. `left`: its registers there
    uint32_t at = kInSelect;
    Cpu left{};
    uint32_t start = 0;          // the function of the game that this host thread runs: the thread's own, or OSExitThread after it
    uint32_t after = 0;          // OSExitThread; 0 for the first thread
    uint32_t nested = 0;         // calls of the game's functions by ours that have not returned
    // while its calls are made again: the return addresses to go on at, the next one last
    std::vector<uint32_t> chain;
    bool again = false, took_state = false;  // took_state: it is the one that ran when the state was taken
    int32_t cpu_budget = 0;      // the clock when its turn came
    jmp_buf end;
    uint32_t entry = 0;          // of the first thread
    void (*prepare)(Cpu*) = nullptr;
};
std::map<uint32_t, GuestThread*> g_threads;  // by the address of the OSThread; the ones that exist on the host
GuestThread* g_running = nullptr;
void (*g_at_function)(Cpu*, uint32_t) = nullptr;  // at_next_function()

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

std::mutex g_waking;
void wake(GuestThread* thread) {
    const std::lock_guard lock(g_waking);
    thread->turn.release();
}

void run(GuestThread* thread, uint32_t t) {
    platform::set_thread_high_priority();
    platform::prefer_big_cores();
    if (!setjmp(thread->end)) {
        if (!thread->entry) {
            thread->turn.acquire();
            if (thread->over) longjmp(thread->end, 1);
            Cpu* c = &thread->cpu;
            if (thread->again) {
                thread->cpu_budget = c->budget;
                c->preempt = 1;  // every function asks ppc_entry where to go on
            } else {
                load(c, t);
                // c->budget is the one the thread before has passed on
                thread->start = ld32(t + kPc), thread->after = c->lr;
            }
            call_game(c, thread->start);
            if (thread->start != thread->after) call_game(c, thread->start = thread->after);
        } else {
            thread->prepare(&thread->cpu);
            thread->start = thread->entry;
            call_game(&thread->cpu, thread->entry);
        }
        fatal("a thread of the game (%08X) ran past its end", t);
    }
    { const std::lock_guard lock(g_waking); }
    delete thread;
}

GuestThread* host_thread(uint32_t t) {
    const auto it = g_threads.find(t);
    if (it != g_threads.end()) {
        if (ld32(t + kPc) == it->second->pc && ld32(t + 4) == it->second->stack) return it->second;
        // The game has ended that thread from outside and uses its OSThread again.
        it->second->over = true;
        wake(it->second);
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
    next->cpu.preempt = g_at_function ? kAtFunction : 0;
    g_running = next;
    const bool over = me->over;  // later the next one may set it, and releases this one then
    wake(next);
    if (!over) me->turn.acquire();
    if (me->over) longjmp(me->end, 1);
}

// No thread is ready: the clock goes on from event to event until an interrupt handler makes one ready.
void wait_for_thread(Cpu* c) {
    const uint32_t msr = c->msr;
    c->msr |= PPC_MSR_EE;
    while (!ld32(machine.addresses.ready_priorities)) {
        skip_to_next(c);
        if (only_own_event(c)) continue;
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

// ---- a thread's calls made again

// the start of the function that the code at `address` belongs to, 0 if there is none
uint32_t function_of(uint32_t address) {
    for (uint32_t i = (address - guestmap::kTextBase) / 4; i < guestmap::kTextSize / 4; i--)
        if (g_ppc_text_table[i]) return guestmap::kTextBase + 4 * i;
    return 0;
}

// Does the function keep its return address where the caller's part of the stack has room for it, before the call at `site`?
bool keeps_return_address(uint32_t function, uint32_t site) {
    uint32_t link = 32, frame = 0;
    for (uint32_t a = function; a < site; a += 4) {
        const uint32_t w = ld32(a), op = w >> 26, reg = w >> 21 & 31, base = w >> 16 & 31, offset = w & 0xFFFF;
        if ((w & 0xFC1FFFFF) == 0x7C0802A6) link = reg;                                      // mflr
        else if (w >> 16 == 0x9421 && offset >= 0x8000) frame = 0x10000 - offset;            // stwu r1, -frame(r1)
        else if (op == 36 && reg == link && base == 1 && offset == frame + 4) return true;   // stw link, frame + 4(r1)
    }
    return false;
}

// The return addresses of a thread that waits with these registers, the innermost first.
bool find_chain(const GuestThread& t, std::vector<uint32_t>& chain, std::string& why) {
    char text[120];
    chain = {t.left.lr};
    for (uint32_t frame = t.left.r[1];;) {
        const uint32_t up = ld32(frame);
        if (!up || up == ~0u) break;  // the first thread's stack ends with -1
        if (up <= frame || up - frame > 0x100000 || chain.size() > 1000) return snprintf(text, sizeof text, "a stack that cannot be followed (%08X: %08X)", frame, up), why = text, false;
        const uint32_t address = ld32(up + 4);
        if (address == t.after || !address) break;
        chain.push_back(address);
        frame = up;
    }
    if (chain.front() == t.after) chain.clear();  // it waits at the start of its first function
    for (const uint32_t& address : chain) {
        const uint32_t site = address - 4, function = site - guestmap::kTextBase < guestmap::kTextSize && !(site & 3) ? function_of(site) : 0;
        const uint32_t w = function ? ld32(site) : 0, op = w >> 26, more = w >> 1 & 0x3FF;
        const bool call = (w & 1) && (op == 18 || op == 16 || (op == 19 && (more == 16 || more == 528)));
        const bool returns = t.after || &address != &chain.back();  // the first function of the first thread does not
        if (call && (!returns || keeps_return_address(function, site))) continue;
        snprintf(text, sizeof text, call ? "the function of the call at %08X keeps its return address elsewhere" : "no call before %08X", call ? site : address);
        return why = text, false;
    }
    return true;
}

// The running thread is where it was: with the registers it had, only the clock has gone on.
void arrive(Cpu* c) {
    GuestThread& t = *g_running;
    *c = t.left;
    c->budget = t.cpu_budget, c->preempt = g_at_function ? kAtFunction : 0;
    t.again = false, t.at = kInSelect;
}

// The start of a function while the calls of the running thread are made again. What ppc_entry returns.
uint32_t go_on(Cpu* c, uint32_t function) {
    GuestThread& t = *g_running;
    const bool last = t.chain.empty();
    const uint32_t to = last ? t.at : function_of(t.chain.back() - 4);
    if (last && to == kInSelect) fatal("a thread of the game cannot go on where it was (%08X)", function);
    if (to != function) {  // this one jumps on into the other, which returns to the same place
        c->pc = to;
        ppc_dispatch(c);
        return 1;
    }
    if (!last) {
        const uint32_t address = t.chain.back();
        t.chain.pop_back();
        // a call through a register finds the next function there
        c->lr = c->ctr = !t.chain.empty() ? function_of(t.chain.back() - 4) : t.at != kInSelect ? t.at : t.left.ctr;
        return address;
    }
    arrive(c);
    if (!std::exchange(t.took_state, false)) take_interrupts(c);
    else if (t.left.preempt & kGiveWay) c->preempt |= kGiveWay, give_way(c, function);
    return 0;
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
    if (g_running->again) return arrive(c), void(c->r[3] = 0);
    const bool yield = c->r[3] != 0;
    c->r[3] = 0;
    if ((int32_t)ld32(at.scheduler_off) > 0) return;
    const uint32_t from = ld32(kCurrentThread);
    if (ld32(kCurrentContext) != from) return;  // an interrupt handler with a context of its own
    const auto better = [&] { return __builtin_clzll((uint64_t)ld32(at.ready_priorities) << 32 | 0x80000000) < (int)ld32(from + kPriority); };
    if (Cpu* below = interrupted()) {
        // A handler ends with this call when it has made a thread ready. The interrupted one changes to it at its next function.
        if (!from || ld16(from + kState) != Running || better()) {
            if (!(below->preempt & kGiveWay)) machine.interrupts.change_wanted = now(c);
            below->preempt |= kGiveWay;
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
    if (next != from || g_running->over) {
        if (g_running->at == kInSelect) g_running->left = *c;
        g_running->nested = nested_calls();
        change_to(c, next);
    }
    c->preempt = g_at_function ? kAtFunction : 0;
    c->r[3] = 0;
}

void give_way(Cpu* c, uint32_t function) {
    if (interrupted() || !(c->msr & PPC_MSR_EE) || (int32_t)ld32(machine.addresses.scheduler_off) > 0) return;  // later
    hardware::flush_pipe(c);
    c->preempt = g_at_function ? kAtFunction : 0;
    GuestThread* me = g_running;
    me->left = *c;  // the function that runs does not know of this call
    me->at = function ? function : kInLoop;
    c->r[3] = 0;
    c->msr &= ~PPC_MSR_EE;
    select_thread(c);
    const int32_t budget = c->budget;
    const uint32_t preempt = c->preempt;  // a save state may be wanted since
    *c = me->left;
    me->at = kInSelect;
    c->budget = budget, c->preempt = preempt;
    take_interrupts(c);
}

void stand_in(uint32_t thread, bool on) {
    static GuestThread own;
    static GuestThread *ran, *its;
    static decltype(g_at_function) at_function;
    if (!on) {
        g_running = ran, g_at_function = at_function;
        if (its) g_threads[thread] = its;
        else g_threads.erase(thread);
        return;
    }
    const auto it = g_threads.find(thread);
    its = it == g_threads.end() ? nullptr : it->second;
    ran = std::exchange(g_running, &own), at_function = std::exchange(g_at_function, nullptr);
    const Addresses& at = machine.addresses;
    st32(at.scheduler_off, 0), st32(at.changed, 0), st32(at.ready_priorities, 0);
    memset(ppc_ptr(at.ready_queues), 0, 8 * 32);
    st16(thread + kState, Running), st32(thread + kQueue, 0), st32(thread + kNext, 0), st32(thread + kPrevious, 0);
    st32(kCurrentThread, thread);
    set_current_context(thread);
}

bool calls_again() { return g_running && g_running->again; }

void at_next_function(void (*run)(Cpu* c, uint32_t function)) {
    g_at_function = run;
    if (g_running) g_running->cpu.preempt |= kAtFunction;
}

namespace {
struct Saved {  // a thread in a state; its return addresses follow, the innermost first
    uint32_t thread, at, start, after, pc, stack, calls;
    Cpu left;
};
static_assert(std::is_trivially_copyable_v<Saved>);
}  // namespace

bool save_threads(Cpu* c, uint32_t function, std::vector<uint8_t>& out, std::string& why) {
    const uint32_t current = ld32(kCurrentThread);
    if (interrupted() || nested_calls() != 1) return why = "one of its functions is called by ours", false;
    if (!current || ld32(kCurrentContext) != current) return why = "no thread of its library runs", false;
    g_running->left = *c, g_running->at = function;
    const auto add = [&](const void* data, size_t size) { out.insert(out.end(), (const uint8_t*)data, (const uint8_t*)data + size); };
    std::map<uint32_t, GuestThread*> threads = g_threads;
    threads[current] = g_running;
    out.clear();
    bool good = true;
    for (const auto& [address, t] : threads) {
        if (t != g_running) {
            // the game has ended that thread, or made a new one of it: host_thread()
            const uint16_t is = ld16(address + kState);
            if (is == Exited || is == Moribund || ld32(address + kPc) != t->pc || ld32(address + 4) != t->stack) continue;
            if (t->at == kInLoop || t->nested != 1) { why = "a thread waits where it cannot be entered again", good = false; break; }
        }
        std::vector<uint32_t> chain;
        if (!find_chain(*t, chain, why)) { good = false; break; }
        Saved s{address, t->at, t->start, t->after, t->pc, t->stack, (uint32_t)chain.size(), t->left};
        s.left.thread = nullptr;
        add(&s, sizeof s), add(chain.data(), 4 * chain.size());
    }
    g_running->at = kInSelect;
    return good;
}

namespace {
bool read_threads(const std::vector<uint8_t>& data, std::map<uint32_t, GuestThread*>* threads) {
    size_t at = 0;
    std::set<uint32_t> seen;
    while (at < data.size()) {
        Saved s;
        if (data.size() - at < sizeof s) return false;
        memcpy(&s, &data[at], sizeof s);
        at += sizeof s;
        if (s.calls > (data.size() - at) / 4 || s.left.pipe > PPC_PIPE_SIZE || !seen.insert(s.thread).second) return false;
        s.left.thread = nullptr;
        if (threads) {
            auto* t = new GuestThread;
            t->at = s.at, t->start = s.start, t->after = s.after, t->pc = s.pc, t->stack = s.stack, t->left = s.left;
            t->chain.resize(s.calls);
            if (s.calls) memcpy(t->chain.data(), &data[at], 4 * s.calls);
            t->again = true, t->nested = 1;
            (*threads)[s.thread] = t;
        }
        at += 4 * s.calls;
    }
    return at > 0;
}
}  // namespace

bool threads_fit(const std::vector<uint8_t>& data) { return read_threads(data, nullptr); }

void load_threads(const std::vector<uint8_t>& data) {
    GuestThread* me = g_running;
    for (const auto& [address, t] : g_threads)
        if (t != me) t->over = true, wake(t);
    g_threads.clear();
    read_threads(data, &g_threads);
    for (const auto& [address, t] : g_threads) pthread_detach(platform::deep_thread([t, address] { run(t, address); }));
    const auto current = g_threads.find(ld32(kCurrentThread));
    if (current == g_threads.end()) fatal("the save state is damaged");
    g_running = current->second;
    g_running->took_state = true;
    g_running->cpu.budget = g_running->left.budget;
    wake(g_running);
    longjmp(me->end, 1);
}

}  // namespace console

// The start of a function while c->preempt is set: an interrupt handler has made a more urgent thread ready, a save state
// is wanted, or the thread's calls are made again after one was loaded.
PPC_PRESERVE(preserve_most) uint32_t ppc_entry(Cpu* c, uint32_t function, uint32_t) {
    if (console::g_running->again) return console::go_on(c, function);
    if (console::g_at_function && !console::interrupted()) console::g_at_function(c, function);
    if (c->preempt & console::kGiveWay) console::give_way(c, function);
    else if (!console::g_at_function) c->preempt = 0;
    return 0;
}
void ppc_resume_failed(Cpu*) { fatal("a thread of the game cannot go on where it was"); }
