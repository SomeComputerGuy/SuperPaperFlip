// SPDX-License-Identifier: MPL-2.0
#include "aside.h"

#include <setjmp.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

#include "../guest_map.h"
#include "../gx/parser.h"
#include "../hardware.h"
#include "../platform.h"
#include "../runtime.h"
#include "clock.h"
#include "devices.h"
#include "interrupts.h"
#include "machine.h"
#include "remote.h"
#include "system.h"
#include "threads.h"
#include "trace.h"

namespace console::aside {

void (*g_check)(bool after) = nullptr;

namespace {

// ---- memory

struct Region { uint32_t at, size; };
constexpr Region kRegions[] = {{guestmap::kTextBase, guestmap::kTextSize}, {guestmap::kTextBase + guestmap::kUncached, guestmap::kTextSize},
                               {guestmap::kMem2Base, guestmap::kMem2Size}, {guestmap::kMem2Base + guestmap::kUncached, guestmap::kMem2Size},
                               {guestmap::kLockedCache, guestmap::kLockedCacheSize}};
constexpr uint32_t kRoom = guestmap::kTextSize + guestmap::kMem2Size + guestmap::kLockedCacheSize, kAll = 2 * kRoom - guestmap::kLockedCacheSize;
constexpr uint8_t kForgotten = 60;  // times that a page was not changed

uint32_t g_page = 0;                // bytes in one
uint8_t* g_copies = nullptr;        // room for all pages; only what is used takes memory
std::vector<uint32_t> g_kept;       // the page of each copy
std::atomic<uint32_t> g_count{0};
std::vector<uint8_t> g_has, g_unchanged;  // for each page: it is kept; how often it was kept for nothing
std::vector<uint32_t> g_usual;      // pages that were changed lately, in order: kept at once, as that costs less than being told
std::atomic<bool> g_watching{false};
std::atomic<uint32_t> g_late{0};
std::atomic_flag g_busy = ATOMIC_FLAG_INIT;
Counts g_counts{};

uint8_t* place(uint32_t page) {
    uint64_t at = (uint64_t)page * g_page;
    for (const Region& r : kRegions) {
        if (at < r.size) return ppc_ptr(r.at + (uint32_t)at);
        at -= r.size;
    }
    return nullptr;
}
bool page_of(const void* address, uint32_t& page) {
    uint32_t ea, before = 0;
    if (!mem::guest_address(address, ea)) return false;
    for (const Region& r : kRegions) {
        if (ea - r.at < r.size) return page = (before + (ea - r.at)) / g_page, true;
        before += r.size;
    }
    return false;
}
void keep(uint32_t page) {
    const uint32_t n = g_count.load(std::memory_order_relaxed);
    memcpy(g_copies + (size_t)n * g_page, place(page), g_page);
    g_kept[n] = page, g_has[page] = 1;
    g_count.store(n + 1, std::memory_order_relaxed);
}

// In a signal handler, of any thread.
bool written(void* address) {
    uint32_t page;
    if (!page_of(address, page)) return false;
    while (g_busy.test_and_set(std::memory_order_acquire)) {}
    bool good = true;
    if (!g_watching.load(std::memory_order_relaxed)) good = g_late.fetch_add(1) < 100;  // it has become free since
    else if (!g_has[page]) {
        good = g_count.load(std::memory_order_relaxed) < g_kept.size();
        if (good) keep(page), g_counts.faults++, good = platform::may_write(place(page), g_page, true);
    }
    g_busy.clear(std::memory_order_release);
    return good;
}

void watch_memory() {
    if (!g_page) {
        g_page = (uint32_t)platform::page_size();
        g_copies = (uint8_t*)platform::room_for(kRoom);
        g_kept.resize(kRoom / g_page), g_has.resize(kAll / g_page), g_unchanged.resize(kAll / g_page);
        platform::catch_writes(written);
    }
    g_late = 0, g_count = 0;
    for (uint32_t page : g_usual) keep(page);
    g_watching = true;
    auto usual = g_usual.begin();
    uint32_t first = 0;
    for (const Region& r : kRegions) {
        const uint32_t end = first + r.size / g_page;
        while (first < end) {
            const uint32_t stop = usual != g_usual.end() && *usual < end ? *usual++ : end;
            if (stop > first && !platform::may_write(place(first), (size_t)(stop - first) * g_page, false)) fatal("the console's memory cannot be watched: %s", platform::last_error().c_str());
            first = stop == end ? end : stop + 1;
        }
    }
}

void bring_back_memory() {
    const uint32_t count = g_count;
    for (const Region& r : kRegions)
        if (!platform::may_write(ppc_ptr(r.at), r.size, true)) fatal("the console's memory cannot be written again: %s", platform::last_error().c_str());
    g_watching = false;
    g_usual.clear();
    for (uint32_t i = count; i-- > 0;) {  // through two addresses the same page may be kept twice: the first one counts
        const uint32_t page = g_kept[i];
        uint8_t *at = place(page), *copy = g_copies + (size_t)i * g_page;
        g_has[page] = 0;
        if (memcmp(at, copy, g_page)) memcpy(at, copy, g_page), g_unchanged[page] = 0;
        else g_unchanged[page] = std::min<uint8_t>(g_unchanged[page] + 1, kForgotten);
        if (g_unchanged[page] < kForgotten) g_usual.push_back(page);
    }
    std::ranges::sort(g_usual);
    g_counts.times++, g_counts.pages += count;
}

struct Stays { uint32_t address; std::vector<uint8_t> bytes; };
std::mutex g_stays_mutex;
std::vector<Stays> g_stays;

// ---- everything else

constexpr uint32_t kLongest = 2;  // sixtieths

// Nothing is due but the reports for the commands to come. The game sees the time of the next retrace, at which it would draw.
void only_reports(Cpu* c) {
    const VideoState& v = machine.video;
    for (uint64_t& due : machine.clock.due) due = kNever;
    machine.graphics.signal_count = 0;
    machine.interrupts.cause = 0, machine.interrupts.timer = 0;
    interrupts_loaded();
    machine.time_offset += v.field_start + v.field_ticks - std::min(now(c), v.field_start + v.field_ticks);
    set_own_event(c, {now(c) + kLongest * v.field_ticks, [](Cpu*) -> bool { leave("it takes too long"); }});
}

jmp_buf g_out;
std::atomic<bool> g_running{false};
const char* g_why = "";
Machine g_machine;  // as it was

void command(uint8_t op, uint8_t again = 0) {  // in a line of its own; `again`: so many bytes come once more after it
    uint8_t line[32] = {op};
    if (again) line[30] = gx::kAgain, line[31] = again;
    hardware::pipe().write(line, sizeof line);
}
void wait_for_graphics() {
    if (g_before_signals) g_before_signals();
}

}  // namespace

bool running() { return g_running.load(std::memory_order_relaxed); }
const char* why() { return g_why; }
const Counts& counts() { return g_counts; }

void leave(const char* why) {
    g_why = why;
    longjmp(g_out, 1);
}

void stays(uint32_t address, const uint8_t* bytes, uint32_t size) {
    const std::lock_guard<std::mutex> lock(g_stays_mutex);
    g_stays.push_back({address, {bytes, bytes + size}});
}

bool run(Cpu* c, const Cpu& as, uint32_t thread, void (*what)(Cpu*)) {
    hardware::flush_pipe(c);
    gx::Pipe& pipe = hardware::pipe();
    const gx::Pipe::State pipe_was = pipe.state();
    if (!pipe_was.linked) return g_why = "the game is making a list of graphics commands", false;
    if (g_check) g_check(false);
    wait_for_graphics();
    hold_signals(true);
    g_machine = machine;
    const auto motor = std::exchange(g_on_motor, nullptr);
    const auto trace_was = std::exchange(g_trace, nullptr);
    const OwnEvent event = own_event();
    const uint32_t nested = nested_calls(), waiting = g_ppc_waiting;
    if (pipe_was.held) {  // whole commands, in a line that is not full yet
        constexpr uint8_t kNothing[32] = {};
        pipe.write(kNothing, sizeof kNothing - pipe_was.held);
    }
    command(gx::kAside);
    watch_memory();
    stand_in(thread, true);
    g_running = true;

    static Cpu mine;  // not on the stack: leave() goes back there
    mine = as;
    mine.pipe = 0, mine.preempt = 0, mine.msr |= PPC_MSR_EE, mine.budget = c->budget;
    volatile bool done = false;
    if (!setjmp(g_out)) {
        only_reports(&mine);
        what(&mine);
        hardware::flush_pipe(&mine);
        done = true;
    } else {
        set_nested_calls(nested), nobody_interrupted();
        gx::Pipe::State empty = pipe_was;
        empty.held = 0;
        pipe.set_state(empty);
        // the rest of a command that is missing, and a report for everything so far
        static constexpr uint8_t kZeros[1 << 16] = {}, kDrawDone[32] = {0x61, 0x45, 0, 0, 2};
        for (int i = 0; i < 64; i++) pipe.write(kZeros, sizeof kZeros);
        pipe.write(kDrawDone, sizeof kDrawDone);
    }
    wait_for_graphics();  // it has read all of it from memory
    hold_signals(false);
    command(gx::kAsideOver, (uint8_t)pipe_was.held);

    g_running = false;
    stand_in(thread, false);
    bring_back_memory();
    {
        const std::lock_guard<std::mutex> lock(g_stays_mutex);
        for (const Stays& s : g_stays) memcpy(ppc_ptr(guestmap::kTextBase | s.address), s.bytes.data(), s.bytes.size());
        g_stays.clear();
    }
    machine = g_machine, bring_back(event);
    g_ppc_waiting = waiting;
    pipe.set_state(pipe_was);
    g_on_motor = motor, g_trace = trace_was;
    if (g_check) g_check(true);
    return done;
}

}  // namespace console::aside
