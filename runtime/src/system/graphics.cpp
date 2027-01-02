// SPDX-License-Identifier: MPL-2.0
#include <cstring>
#include <mutex>
#include <vector>

#include "../runtime.h"
#include "devices.h"
#include "interrupts.h"
#include "machine.h"
#include "trace.h"

namespace console {

void (*g_before_signals)() = nullptr;
void (*g_cache_written)(uint32_t address, uint32_t size) = nullptr;
void (*g_cache_dropped)(uint32_t address, uint32_t size) = nullptr;
bool (*g_picture_copied)(uint32_t to, uint32_t from, uint32_t size) = nullptr;

namespace {

constexpr uint32_t kStatus = 0x0A, kToken = 0x0E, kBox = 0x10;
// The time between a command and its report, as if the picture had been drawn by then.
constexpr uint64_t kSignalTicks = 6000;
constexpr size_t kMostSignals = sizeof(GraphicsState::signals) / sizeof(GraphicsState::Signal);
GraphicsState& state() { return machine.graphics; }

std::mutex g_mutex;             // the stream may be read on a thread of its own
std::vector<std::pair<uint32_t, DrawnBox>> g_seen;  // since the game thread looked last

// bits 0 and 1: token and "draw done" may interrupt; 2 and 3: they have come
void update_line(Cpu* c) {
    set_line(c, Line::Token, (state().status & 5) == 5);
    set_line(c, Line::Drawn, (state().status & 10) == 10);
}

void signal_arrives(Cpu* c, uint64_t) {
    GraphicsState& s = state();
    if (!s.signal_count) return;
    const uint32_t what = s.signals[0].what;
    const DrawnBox& box = s.signals[0].box;
    const uint16_t edges[] = {box.left, box.right, box.top, box.bottom};
    for (uint32_t i = 0; i < 4; i++) s.pixel_engine.write(kBox + 2 * i, edges[i], 2);
    memmove(s.signals, s.signals + 1, sizeof *s.signals * --s.signal_count);
    if (s.signal_count) schedule(c, Event::Drawn, s.signals[0].at);
    if (what == kDrawn) s.status |= 8;
    else s.token = what & 0xFFFF;
    if (what & kWithInterrupt) s.status |= 4;
    update_line(c);
}

}  // namespace

void graphics_start() {
    state() = GraphicsState();
    g_seen.clear();
    set_handler(Event::Drawn, signal_arrives);
}

void graphics_signal(uint32_t signal, const DrawnBox& box) {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_seen.push_back({signal, box});
}

void hold_signals(bool on) {
    static decltype(g_seen) held;
    const std::lock_guard<std::mutex> lock(g_mutex);
    if (on) held.swap(g_seen);
    else g_seen.swap(held);
    (on ? g_seen : held).clear();
}

bool graphics_signals_wait() {
    const std::lock_guard<std::mutex> lock(g_mutex);
    return !g_seen.empty();
}

void graphics_loaded() {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_seen.clear();
}

void look_for_signals(Cpu* c) {
    if (g_before_signals) g_before_signals();
    const std::lock_guard<std::mutex> lock(g_mutex);
    GraphicsState& s = state();
    for (const auto& [signal, box] : g_seen) {
        if (s.signal_count == kMostSignals) fatal("the game waits for too many reports of the graphics chip");
        trace(c, "signal", signal);
        s.signals[s.signal_count++] = {now(c) + kSignalTicks, signal, box};
        schedule(c, Event::Drawn, s.signals[0].at);
    }
    g_seen.clear();
}

uint32_t graphics_read(Cpu* c, uint32_t address, uint32_t size) {
    const uint32_t at = address & 0xFFF;
    if (address >> 12 == 0xCC000) return at ? state().command_processor.read(at, size) : 0xC;  // it has read and drawn everything
    look_for_signals(c);
    if (at == kStatus) return state().status;
    if (at == kToken) return state().token;
    return state().pixel_engine.read(at, size);
}

void graphics_write(Cpu* c, uint32_t address, uint32_t v, uint32_t size) {
    const uint32_t at = address & 0xFFF;
    if (address >> 12 == 0xCC000) return state().command_processor.write(at, v, size);
    if (at != kStatus) return state().pixel_engine.write(at, v, size);
    state().status = (state().status & 0xC & ~v) | (v & 3);  // a report is taken back by writing its bit
    update_line(c);
}

}  // namespace console
