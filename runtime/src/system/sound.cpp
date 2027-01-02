// SPDX-License-Identifier: MPL-2.0
// Follows runtime/hw/dsp.cpp and ai.cpp of The Conduit Recomp (MIT, licenses/LICENSE-conduit.txt; commit 2e6561533af1).
//
// A list of commands is carried out as soon as it arrives (sound_mixer.h), but counts as done only after a fixed time, so that
// a run does not depend on how long that takes here.
#include <cstring>

#include "../guest_map.h"
#include "../runtime.h"
#include "devices.h"
#include "interrupts.h"
#include "machine.h"

namespace console {

void (*g_on_sound)(const int16_t* pairs, uint32_t count, uint32_t rate) = nullptr;

namespace {

constexpr uint32_t kControl = 0x0A, kAddress = 0x30, kLength = 0x36, kLeft = 0x3A;
constexpr uint32_t kReset = 0x001, kHalt = 0x004, kTransferred = 0x008, kArrived = 0x080, kFinished = 0x020;  // bits of the control register
constexpr uint32_t kProgramAddress = 0x80F3A001, kProgramSize = 0x80F3A002;
constexpr uint32_t kRomReady = 0x8071FEED, kProgramStarts = 0x80F3D001, kStarted = 0xDCD10000, kListDone = 0xDCD10002, kGoOn = 0xCDD10003;
constexpr uint64_t kStartTicks = 6000, kListTicks = 40000;
SoundState& state() { return machine.sound; }

void update_line(Cpu* c) {
    const uint32_t r = state().control;
    set_line(c, Line::Sound, (r & 0x18) == 0x18 || (r & 0x60) == 0x60 || (r & 0x180) == 0x180);  // reported and enabled
}

void send_later(Cpu* c, uint32_t mail, uint64_t ticks) {
    SoundState& s = state();
    if (s.later_count == 8) fatal("the sound processor has too many answers on their way");
    s.later[s.later_count++] = {now(c) + ticks, mail};
    schedule(c, Event::SoundMail, s.later[0].at);
}

void mail_arrives(Cpu* c, uint64_t) {
    SoundState& s = state();
    if (!s.later_count) return;
    if (s.mail_count == 8) fatal("the game does not read the sound processor's mails");
    s.mails[s.mail_count++] = s.later[0].value;
    memmove(s.later, s.later + 1, sizeof *s.later * --s.later_count);
    if (s.later_count) schedule(c, Event::SoundMail, s.later[0].at);
    s.control |= kArrived;
    update_line(c);
}

// Mails come in pairs, an order and its value. The program in the ROM is told by them what to load and start; the game's
// own program takes lists of commands.
void take_mail(Cpu* c, uint32_t mail) {
    SoundState& s = state();
    const uint32_t order = s.order;
    if (!order) {
        if (s.started && mail == kGoOn) return;
        if (mail >> 16 != (s.started ? 0xBABE : 0x80F3)) fatal("unknown mail %08X to the sound processor", mail);
        s.order = mail;
        return;
    }
    s.order = 0;
    if (s.started) {
        if (s.mixes) mix(s.mixer, mail, order & 0xFFFF);
        return send_later(c, kListDone, kListTicks);
    }
    if (order == kProgramAddress) s.program = mail;
    if (order == kProgramSize) s.program_size = mail & 0xFFFF;
    if (order != kProgramStarts) return;
    s.started = true;
    s.mixes = is_known_mixer(s.program, s.program_size);
    if (!s.mixes) LOG("[sound] unknown program for the sound processor: no sound");
    mixer_start(s.mixer);
    send_later(c, kStarted, kStartTicks);
}

uint32_t blocks() { return state().registers.read(kLength, 2) & 0x7FFF; }  // of 32 bytes
// Blocks take 8 pairs of samples each. The rates come from a clock of 54 MHz divided by 1686 (32 kHz) or 1124 (48 kHz).
uint64_t block_ticks(uint32_t count) { return (uint64_t)count * 8 * (state().streaming & 0x40 ? 1686 : 1124) * kTicksPerSecond / 54'000'000; }

void play(uint32_t address, uint32_t count) {
    if (address & 0x10000000 ? (address & 0x0FFFFFFF) + count * 32 > guestmap::kMem2Size : address + count * 32 > guestmap::kMem1Size) return;
    static int16_t pairs[0x8000 * 8][2];
    for (uint32_t i = 0; i < count * 8; i++)
        for (int side = 0; side < 2; side++) pairs[i][1 - side] = (int16_t)ld16(guestmap::kTextBase | (address + i * 4 + side * 2));  // the right one comes first
    g_on_sound(pairs[0], count * 8, state().streaming & 0x40 ? 32000 : 48000);
}

void transfer(Cpu* c, uint64_t at) {
    if (!(state().registers.read(kLength, 2) & 0x8000)) return;
    if (g_on_sound && blocks()) play(state().registers.read(kAddress, 4) & 0x1FFFFFE0, blocks());
    schedule(c, Event::SoundTransfer, at + block_ticks(blocks() ? blocks() : 1));
    state().control |= kTransferred;
    update_line(c);
}

uint32_t read16(Cpu* c, uint32_t at) {
    SoundState& s = state();
    switch (at) {
    case 0x00: case 0x02: return 0;  // the sound processor has taken the mail
    case 0x04: return s.mail_count ? s.mails[0] >> 16 | 0x8000 : 0;
    case 0x06: {
        if (!s.mail_count) return 0;
        const uint32_t mail = s.mails[0];
        memmove(s.mails, s.mails + 1, sizeof *s.mails * --s.mail_count);
        return mail & 0xFFFF;
    }
    case kControl: return s.control;
    case kLeft: {
        const uint64_t end = due(Event::SoundTransfer), time = now(c);
        return end == kNever || end <= time ? 0 : (uint32_t)((end - time) / block_ticks(1));
    }
    default: return s.registers.read(at, 2);
    }
}

void write16(Cpu* c, uint32_t at, uint32_t v) {
    SoundState& s = state();
    switch (at) {
    case 0x00: s.mail_high = v; return;
    case 0x02: return take_mail(c, s.mail_high << 16 | v);
    case 0x04: case 0x06: return;
    case kControl: {
        const uint32_t before = s.control, reported = kTransferred | kFinished | kArrived;
        s.control = (before & reported & ~v) | (v & 0x956);  // a reported interrupt is taken back by writing its bit
        if (v & kReset) s.later_count = s.mail_count = 0, s.started = false, s.order = 0, schedule(c, Event::SoundMail, kNever);
        if (before & kHalt && !(v & kHalt) && !s.started && !s.mail_count) s.mails[s.mail_count++] = kRomReady;
        return update_line(c);
    }
    case 0x28: s.control |= kFinished; return update_line(c);  // a transfer of the memory that only the GameCube has
    case kLength: {
        const bool ran = due(Event::SoundTransfer) != kNever;
        s.registers.write(at, v, 2);
        if (!(v & 0x8000)) schedule(c, Event::SoundTransfer, kNever);
        else if (!ran) transfer(c, now(c));  // a transfer that runs goes on with the new values after its end
        return;
    }
    default: s.registers.write(at, v, 2);
    }
}

}  // namespace

void sound_start() {
    state() = SoundState();
    state().control = kHalt | 0x800;
    set_handler(Event::SoundTransfer, transfer);
    set_handler(Event::SoundMail, mail_arrives);
}

uint32_t sound_read(Cpu* c, uint32_t at, uint32_t size) {
    if (size == 4) {
        const uint32_t high = read16(c, at);
        return high << 16 | read16(c, at + 2);
    }
    if (size != 2) fatal("the game reads a byte of the sound processor's register %02X", at);
    return read16(c, at);
}

void sound_write(Cpu* c, uint32_t at, uint32_t v, uint32_t size) {
    if (size == 4) return write16(c, at, v >> 16), write16(c, at + 2, v & 0xFFFF);
    if (size != 2) fatal("the game writes a byte to the sound processor's register %02X", at);
    write16(c, at, v);
}

// The sound interface: its control register, volume, and a counter of samples that the game measures the time with.
uint32_t streaming_read(Cpu* c, uint32_t at) {
    const SoundState& s = state();
    if (at == 0x00) return s.streaming;
    if (at == 0x08) return s.streaming & 1 ? (uint32_t)((now(c) - s.counted_from) * (s.streaming & 2 ? 48000 : 32000) / kTicksPerSecond) : 0;
    return 0;
}

void streaming_write(Cpu* c, uint32_t at, uint32_t v) {
    SoundState& s = state();
    if (at != 0x00) return;  // the volume and the alarm of music streamed from the disc, which the game does not use
    if (v & 0x20 || (v & 1 && !(s.streaming & 1))) s.counted_from = now(c);
    s.streaming = v & ~0x28u;
}

}  // namespace console
