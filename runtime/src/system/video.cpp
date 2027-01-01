// SPDX-License-Identifier: MPL-2.0
// Follows runtime/hw/vi.cpp of The Conduit Recomp (MIT, licenses/LICENSE-conduit.txt; commit 2e6561533af1).
#include "devices.h"
#include "interrupts.h"
#include "machine.h"
#include "rate.h"

namespace console {

void (*g_on_retrace)(uint32_t fields) = nullptr;

namespace {

constexpr uint32_t kFormat = 0x02, kInterrupts = 0x30, kLine = 0x2C, kColumn = 0x2E, kCable = 0x6E;
constexpr uint32_t kLinesPerPicture = 525;
VideoState& state() { return machine.video; }

void update_line(Cpu* c) {
    bool on = false;
    for (uint32_t r = kInterrupts; r < kInterrupts + 16; r += 4) on |= (state().registers.bytes[r] & 0x90) == 0x90;  // has come, enabled
    set_line(c, Line::Video, on);
}

void retrace(Cpu* c, uint64_t at) {
    VideoState& s = state();
    s.field_start = at;
    s.fields++;
    schedule(c, Event::Retrace, at + s.field_ticks);
    if (g_on_retrace) g_on_retrace(s.fields);
    rate::retrace(c);
    // The first two of the four places for interrupts are the starts of the two fields; the game treats them alike. The
    // other two are for watching the beam, which nothing here needs.
    for (uint32_t r : {kInterrupts, kInterrupts + 4}) {
        if (!(s.registers.bytes[r] & 0x10)) continue;
        s.registers.bytes[r] |= 0x80;
        break;
    }
    update_line(c);
}

// where the beam is, in halves of a line since the start of the picture
uint32_t half_lines(const Cpu* c, uint32_t& column) {
    const VideoState& s = state();
    const bool every_line = s.registers.read(kFormat, 2) & 4;
    const uint32_t per_field = every_line ? 2 * kLinesPerPicture : kLinesPerPicture;
    const uint64_t passed = (now(c) - s.field_start) * per_field;
    column = (uint32_t)(passed % s.field_ticks * 429 / s.field_ticks);
    return (uint32_t)(passed / s.field_ticks % per_field) + (!every_line && s.fields & 1 ? kLinesPerPicture : 0);
}

}  // namespace

void video_start(Cpu* c, uint32_t field_ticks, bool component_cable) {
    state() = VideoState();
    state().field_ticks = field_ticks;
    state().registers.write(kCable, component_cable, 2);
    set_handler(Event::Retrace, retrace);
    schedule(c, Event::Retrace, field_ticks);
}

uint32_t video_read(Cpu* c, uint32_t at, uint32_t size) {
    if (at >= kLine && at < kLine + 4) {
        uint32_t column;
        const uint32_t half = half_lines(c, column);
        state().registers.write(kLine, half / 2 + 1, 2);
        state().registers.write(kColumn, half % 2 * 429 + column + 1, 2);
    }
    return state().registers.read(at, size);
}

void video_write(Cpu* c, uint32_t at, uint32_t v, uint32_t size) {
    state().registers.write(at, v, size);
    if (at >= kInterrupts && at < kInterrupts + 16) update_line(c);
}

}  // namespace console
