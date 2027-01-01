// SPDX-License-Identifier: MPL-2.0
// The devices the game reaches through registers. Each block takes offsets into its part of the address space, and 1, 2 or
// 4 bytes at a time.
#pragma once
#include <cstdint>

#include "ppc.h"
#include "sound_mixer.h"

namespace console {

// Registers that only keep what was written, in the console's byte order.
template <uint32_t Size>
struct Kept {
    uint8_t bytes[Size];
    uint32_t read(uint32_t at, uint32_t size) const {
        uint32_t v = 0;
        for (uint32_t i = 0; i < size; i++) v = v << 8 | bytes[at + i];
        return v;
    }
    void write(uint32_t at, uint32_t v, uint32_t size) {
        for (uint32_t i = 0; i < size; i++) bytes[at + i] = (uint8_t)(v >> 8 * (size - 1 - i));
    }
};

// ---- video.cpp: the video interface, 0xCC002000
struct VideoState {
    Kept<0x80> registers;
    uint32_t field_ticks;   // from one retrace to the next: 1/59.94 s
    uint64_t field_start;
    uint32_t fields;        // since the start
};
void video_start(Cpu* c, uint32_t field_ticks, bool component_cable);
uint32_t video_read(Cpu* c, uint32_t at, uint32_t size);
void video_write(Cpu* c, uint32_t at, uint32_t v, uint32_t size);
// Called at each retrace, before its interrupt: the place where the host may wait for its screen.
extern void (*g_on_retrace)(uint32_t fields);

// ---- sound.cpp: the sound processor's mailboxes and transfers, 0xCC005000, and the sample clock, 0xCD006C00
struct SoundState {
    Kept<0x40> registers;
    uint32_t control;       // CC00500A
    uint32_t mail_high;     // of a mail that is being written
    uint32_t order;         // the first mail of a pair
    uint32_t program, program_size;  // what the program in the ROM is to load
    bool mixes;             // it is the program that mix() stands for
    MixerState mixer;
    bool started;           // the game's program runs on the sound processor, no longer the one in its ROM
    struct Mail { uint64_t at; uint32_t value; } later[8];  // from the sound processor, in order
    uint32_t mails[8];      // that have arrived and were not read
    uint32_t later_count, mail_count;
    uint32_t streaming;     // CD006C00
    uint64_t counted_from;  // where the sample counter was 0
};
void sound_start();
uint32_t sound_read(Cpu* c, uint32_t at, uint32_t size);
void sound_write(Cpu* c, uint32_t at, uint32_t v, uint32_t size);
uint32_t streaming_read(Cpu* c, uint32_t at);
void streaming_write(Cpu* c, uint32_t at, uint32_t v);
// Takes the sound at the moment when the console begins to play it: pairs of samples, left and right, `rate` a second (32000
// or 48000). nullptr: nobody hears it.
extern void (*g_on_sound)(const int16_t* pairs, uint32_t count, uint32_t rate);

// ---- graphics.cpp: what the graphics chip reports back: 0xCC001000 (pixel engine), 0xCC000000 (command processor)
// The part of the picture that was drawn on since the game cleared this (the chip's bounding box), in pixels.
struct DrawnBox { uint16_t left = 1023, right = 0, top = 1023, bottom = 0; };
struct GraphicsState {
    Kept<0x20> pixel_engine;
    Kept<0x80> command_processor;
    uint32_t status;        // CC00100A
    uint32_t token;         // CC00100E
    struct Signal { uint64_t at; uint32_t what; DrawnBox box; } signals[32];  // on their way, in order; as in graphics_signal
    uint32_t signal_count;
};
void graphics_start();
uint32_t graphics_read(Cpu* c, uint32_t address, uint32_t size);
void graphics_write(Cpu* c, uint32_t address, uint32_t v, uint32_t size);
// For who reads the stream of commands (on any thread): it has come to a token, to a token that also interrupts, or to
// "draw done". The game reads the box after it has waited for one of these, so it comes along.
constexpr uint32_t kWithInterrupt = 0x10000, kDrawn = 0x20000;
void graphics_signal(uint32_t signal, const DrawnBox& box = {});
// Takes the signals of all commands so far. They arrive a fixed time later, whenever the stream is really read.
void look_for_signals(Cpu* c);
// What happens aside (aside.h) has its own: those of before are held until `on` is false, and the ones in between are dropped.
void hold_signals(bool on);
// for save states: signals that nobody has taken yet; the ones from before a state was loaded are gone
bool graphics_signals_wait();
void graphics_loaded();
// If the stream is read on another thread: waits until all signals of the commands so far are there.
extern void (*g_before_signals)();
// The processor has memory of its own for what it reads and writes (its cache), so the game tells when the graphics chip
// is to see what it wrote, and before it reads what a device has written.
extern void (*g_cache_written)(uint32_t address, uint32_t size);
extern void (*g_cache_dropped)(uint32_t address, uint32_t size);
extern bool (*g_picture_copied)(uint32_t to, uint32_t from, uint32_t size);  // for the graphics chip alone; true: done (gx::GraphicsThread::copied)

// ---- peripherals.cpp: expansion interface (0xCD006800), controller ports (0xCD006400), memory interface (0xCC004000),
// drive (0xCD006000), and the system processor's registers (0xCD800000, the same as 0xCD000000)
struct PeripheralState {
    uint32_t expansion[3][5];
    uint32_t expansion_command;
    uint32_t clock_start;   // the battery-backed clock at the start of the console, in seconds since 2000
    uint32_t ports[0x40];
    Kept<0x80> memory;
    Kept<0x30> drive;
    Kept<0x400> system;
};
uint32_t peripherals_read(Cpu* c, uint32_t address, uint32_t size);
void peripherals_write(Cpu* c, uint32_t address, uint32_t v, uint32_t size);

// ---- registers.cpp: all of them by address
uint32_t register_read(Cpu* c, uint32_t address, uint32_t size);
void register_write(Cpu* c, uint32_t address, uint32_t v, uint32_t size);

}  // namespace console
