// SPDX-License-Identifier: MPL-2.0
// The registers for requests and the queue of answers (ios.h says where this comes from).
#include "ios.h"

#include <algorithm>
#include <cstring>

#include "../runtime.h"
#include "disc_reader.h"
#include "machine.h"
#include "own_words.h"
#include "trace.h"

namespace console {
namespace {

// bits of the control register: the game has a request, the system has taken it, an answer is there; which of the last
// two may interrupt
constexpr uint32_t kSend = 1, kTaken = 2, kAnswered = 4, kAnsweredInterrupts = 0x10, kTakenInterrupts = 0x20;
constexpr uint32_t kReport = 1u << 30;
constexpr uint64_t kAnswerTicks = 6000;  // 0.1 ms
IosState& state() { return machine.ios; }
uint32_t g_changes_device = 0;  // the request whose answer waits for the device to take a save file (nand::on_its_way)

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

void insert(const IosState::Reply& reply) {
    IosState& s = state();
    uint32_t i = s.reply_count++;
    for (; i > s.waiting && s.replies[i - 1].at > reply.at; i--) s.replies[i] = s.replies[i - 1];
    s.replies[i] = reply;
}

// the next answer comes a little later
void put_off(Cpu* c) {
    IosState& s = state();
    IosState::Reply& next = s.replies[s.waiting];
    IosState::Reply later = next;
    later.at = now(c) + 10 * kAnswerTicks;
    memmove(&next, &next + 1, sizeof next * (--s.reply_count - s.waiting));
    insert(later);
    schedule_reply(c);
}

void reply_due(Cpu* c, uint64_t) {
    IosState& s = state();
    if (s.waiting >= s.reply_count) return;
    IosState::Reply& next = s.replies[s.waiting];
    if (next.request == g_changes_device) {
        if (nand::on_its_way()) return put_off(c);
        g_changes_device = 0;
        if (!nand::settle()) next.result = nand::kNotWritten;
    }
    // not read yet; while the disc is lost, the game stands still from its next retrace on (live.cpp)
    if (next.length && !disc_reader::take(next.offset, next.length, ppc_ptr(next.target))) return put_off(c);
    const IosState::Reply& r = s.replies[s.waiting++];
    if (r.length) own_words::loaded(r.offset, r.length, r.target);
    if (r.length && g_cache_written) g_cache_written(r.target, r.length);
    schedule_reply(c);
    deliver(c);
}

std::string name_of(uint32_t file) { return file < std::size(state().files) ? state().files[file].path : ""; }

// for the record of a run
std::string words(const Request& r, const std::string& file) {
    static const char* const kNames[] = {"?", "open", "close", "read", "write", "seek", "ioctl", "ioctlv"};
    const auto text = [](uint32_t address) { return std::string(" ") + (const char*)ppc_ptr(cached(address)); };
    std::string all = (r.command == 1 ? text(r.a[0]).substr(1) : file) + " " + kNames[r.command < 8 ? r.command : 0];
    char more[64] = "";
    if (r.command == 3 || r.command == 4) snprintf(more, sizeof more, " %u bytes", r.a[1]);
    if (file == "/dev/di" && r.command == 6 && r.a[0] == 0x71) snprintf(more, sizeof more, " %u bytes at %llX", ld32(cached(r.a[1]) + 4), (unsigned long long)ld32(cached(r.a[1]) + 8) << 2);
    all += more;
    if (file != "/dev/fs") return all;
    if (r.command == 7) return all + text(ld32(cached(r.a[3])));
    return all + text(r.a[1] + (r.a[0] == 3 || r.a[0] == 5 || r.a[0] == 9 ? 6 : 0)) + (r.a[0] == 8 ? " to" + text(r.a[1] + 64) : "");
}

void take_request(Cpu* c) {
    IosState& s = state();
    const uint32_t address = cached(s.message);
    Request request{ld32(address), {}};
    for (uint32_t i = 0; i < 5; i++) request.a[i] = ld32(address + 0xC + 4 * i);
    IosState::Reply reply{now(c) + kAnswerTicks, s.message, 0, 0, 0, 0};
    const std::string file = !g_trace ? "" : name_of(ld32(address + 8));
    const auto changes = nand::changes();
    reply.result = carry_out(request, ld32(address + 8), reply);
    if (nand::changes() != changes) g_changes_device = reply.request;
    if (g_trace) trace(c, ("request " + words(request, file) + ":").c_str(), request.command == 1 ? 0 : request.a[0], (uint32_t)reply.result);
    if (reply.result == kNoAnswer) return;
    if (reply.length) {
        disc_reader::ask(reply.offset, reply.length);
        // The drive reads one after the other: 2 ms to find the place, then 50 MB a second.
        s.drive_free = std::max(s.drive_free, now(c)) + kTicksPerSecond / 500 + reply.length * kTicksPerSecond / 50'000'000;
        reply.at = s.drive_free;
    }
    if (s.reply_count == sizeof s.replies / sizeof *s.replies) fatal("the game has too many requests open");
    insert(reply);
    schedule_reply(c);
}

}  // namespace

void ios_start(disc::Partition* disc, uint32_t title) {
    state() = IosState();
    g_changes_device = 0;
    state().title = title;
    disc_reader::start(disc);
    set_handler(Event::Reply, reply_due);
}

void ios_loaded() {
    disc_reader::forget();
    g_changes_device = 0;
    for (uint32_t i = state().waiting; i < state().reply_count; i++)
        if (state().replies[i].length) disc_reader::ask(state().replies[i].offset, state().replies[i].length);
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
