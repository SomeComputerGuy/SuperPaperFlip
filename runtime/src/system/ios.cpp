// SPDX-License-Identifier: MPL-2.0
// The registers for requests and the queue of answers (ios.h says where this comes from).
#include "ios.h"

#include <algorithm>
#include <cstring>

#include "../runtime.h"
#include "machine.h"
#include "trace.h"

namespace console {
namespace {

// bits of the control register: the game has a request, the system has taken it, an answer is there; which of the last
// two may interrupt
constexpr uint32_t kSend = 1, kTaken = 2, kAnswered = 4, kAnsweredInterrupts = 0x10, kTakenInterrupts = 0x20;
constexpr uint32_t kReport = 1u << 30;
constexpr uint64_t kAnswerTicks = 6000;  // 0.1 ms
disc::Partition* g_disc = nullptr;
IosState& state() { return machine.ios; }

void update_line(Cpu* c) {
    IosState& s = state();
    if ((s.control & kAnswered && s.control & kAnsweredInterrupts) || (s.control & kTaken && s.control & kTakenInterrupts)) s.reported |= kReport;
    set_line(c, Line::System, s.reported & s.enabled);
}

// The register holds one answer; the next one follows when the game has taken it.
void deliver(Cpu* c) {
    IosState& s = state();
    if (!s.waiting || s.control & kAnswered) return;
    const uint32_t request = cached(s.replies[0].request);
    s.answer = s.replies[0].request;
    st32(request + 8, ld32(request));
    st32(request, 8);
    st32(request + 4, (uint32_t)s.replies[0].result);
    s.waiting--;
    memmove(s.replies, s.replies + 1, sizeof *s.replies * --s.reply_count);
    s.control |= kAnswered;
    update_line(c);
}

void schedule_reply(Cpu* c) {
    const IosState& s = state();
    schedule(c, Event::Reply, s.waiting < s.reply_count ? s.replies[s.waiting].at : kNever);
}

void reply_due(Cpu* c, uint64_t) {
    IosState& s = state();
    const IosState::Reply& r = s.replies[s.waiting++];
    if (r.length && !g_disc->read(r.offset, r.length, ppc_ptr(r.target))) fatal("cannot read the disc at %llX", (unsigned long long)r.offset);
    schedule_reply(c);
    deliver(c);
}

void take_request(Cpu* c) {
    IosState& s = state();
    const uint32_t address = cached(s.message);
    Request request{ld32(address), {}};
    for (uint32_t i = 0; i < 5; i++) request.a[i] = ld32(address + 0xC + 4 * i);
    IosState::Reply reply{now(c) + kAnswerTicks, s.message, 0, 0, 0, 0};
    reply.result = carry_out(request, ld32(address + 8), reply);
    trace(c, "request", request.command << 16 | (request.a[0] & 0xFFFF), (uint32_t)reply.result);
    if (reply.result == kNoAnswer) return;
    if (reply.length) {
        // The drive reads one after the other: 2 ms to find the place, then 50 MB a second.
        s.drive_free = std::max(s.drive_free, now(c)) + kTicksPerSecond / 500 + reply.length * kTicksPerSecond / 50'000'000;
        reply.at = s.drive_free;
    }
    if (s.reply_count == sizeof s.replies / sizeof *s.replies) fatal("the game has too many requests open");
    uint32_t i = s.reply_count++;
    for (; i > s.waiting && s.replies[i - 1].at > reply.at; i--) s.replies[i] = s.replies[i - 1];
    s.replies[i] = reply;
    schedule_reply(c);
}

}  // namespace

void ios_start(disc::Partition* disc, uint32_t title) {
    state() = IosState();
    state().title = title;
    g_disc = disc;
    set_handler(Event::Reply, reply_due);
}

uint32_t requests_read(Cpu*, uint32_t at) {
    const IosState& s = state();
    switch (at) {
    case 0x00: return s.message;
    case 0x04: return s.control;
    case 0x08: return s.answer;
    case 0x30: return s.reported;
    default: return s.enabled;
    }
}

void requests_write(Cpu* c, uint32_t at, uint32_t v) {
    IosState& s = state();
    switch (at) {
    case 0x00: s.message = v; return;
    case 0x04:
        s.control = (s.control & (kTaken | kAnswered) & ~v) | (v & (kAnsweredInterrupts | kTakenInterrupts));
        if (v & kSend) take_request(c), s.control |= kTaken;
        deliver(c);
        return update_line(c);
    case 0x08: return;
    case 0x30: s.reported &= ~v; return update_line(c);
    default: s.enabled = v; return update_line(c);
    }
}

}  // namespace console
