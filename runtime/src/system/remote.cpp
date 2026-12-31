// SPDX-License-Identifier: MPL-2.0
// The calculation follows aurora's lib/revolution/kpad.cpp (MIT, licenses/LICENSE-aurora.txt; commit f77492f74b0a), with
// the constants, limits and the slow turning of "upright" that the game's own library has.
#include "remote.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../runtime.h"
#include "clock.h"
#include "machine.h"
#include "trace.h"

namespace console {

input::Remote (*g_player)(uint64_t time) = nullptr;
float g_stick[2];
void (*g_on_step)() = nullptr;
void (*g_on_motor)(bool on) = nullptr;

namespace {

constexpr float kEdge = 0.5f;  // the game's pointer is at the edge of the picture at half of the library's range
constexpr uint32_t kSamplesPerSecond = 200;
constexpr uint32_t kRepeated = 0x80000000;  // among the held buttons: it counts as pressed again
constexpr int32_t kNoRemote = -1;
constexpr uint32_t kNoExtension = 253;
constexpr float kLimit = 3.4f, kTurn = 0.05f;
constexpr float kPush = 4.4f, kAcross = 0.6f;  // g, beside gravity; the part of it that goes across the Remote

RemoteState& state() { return machine.remote; }

float length(float x, float y, float z = 0) { return (float)std::sqrt((double)(x * x + y * y + z * z)); }

// A shake: the sensor feels the Remote pushed down, up and down again within 0.2 s, as strongly as it can measure. The game's
// gauges count each turn that goes beyond 1 g on both sides, most of them along any axis, one only across the Remote.
bool shaking(uint64_t sample, float& push) {
    constexpr uint32_t kSamples = kSamplesPerSecond / 5;
    const uint64_t since = sample + 1 - state().shaken;
    if (!state().shaken || since >= kSamples) return false;
    const float part = 4 * (float)since / kSamples;
    push = -kPush * (part < 1 ? part : part < 3 ? 2 - part : part - 4);
    return true;
}

void take_sample(const float* felt, float push) {
    RemoteState& s = state();
    const float before[] = {s.acceleration[0], s.acceleration[1], s.acceleration[2]};
    float a[3];
    for (int i = 0; i < 3; i++) {
        a[i] = std::clamp(felt[i] + (i == 1 ? push : i == 2 ? kAcross * push : 0), -kLimit, kLimit);
        const float change = a[i] - s.acceleration[i], size = std::fabs(change);
        float part = 1;
        if (size < s.radius) part = size / s.radius, part *= part, part *= part;
        s.acceleration[i] += part * s.sensitivity * change;
    }
    s.change = length(before[0] - s.acceleration[0], before[1] - s.acceleration[1], before[2] - s.acceleration[2]);
    // how far it is tipped to one side, from what was felt before smoothing; the more the push differs from gravity, the less it says about that
    const float across = length(a[0], a[1]), all = length(a[0], a[1], a[2]);
    if (all == 0 || all >= 2) return;
    const float near = all > 1 ? 2 - all : all, turn = near * (near * kTurn);
    const float x = s.upright[0] + turn * (across / all - s.upright[0]), y = s.upright[1] + turn * (-a[2] / all - s.upright[1]), size = length(x, y);
    if (size != 0) s.upright[0] = x / size, s.upright[1] = y / size;
}

uint32_t repeat(uint32_t held, uint32_t pressed, uint32_t released, uint32_t samples) {
    RemoteState& s = state();
    if (pressed || released) {
        s.repeat_time = 0, s.repeat_next = s.repeat_delay;
        return pressed && s.repeat_pulse ? kRepeated : 0;
    }
    if (!held || !s.repeat_pulse) return 0;
    s.repeat_time += samples;
    if (s.repeat_time < s.repeat_next) return 0;
    s.repeat_next += s.repeat_pulse;
    return kRepeated;
}

// KPADRead(channel, reports, how many fit): returns how many there are, one for each sample since the last call, the newest first.
// The game takes the buttons from the newest, and adds up the acceleration of all.
void read(Cpu* c) {
    constexpr uint32_t kReport = 0x84;
    enum : uint32_t { Held = 0, Pressed = 4, Released = 8, Acceleration = 0x0C, Size = 0x18, Change = 0x1C, Position = 0x20, Moved = 0x28, Speed = 0x30,
                      Horizon = 0x34, Distance = 0x48, Upright = 0x54, Extension = 0x5C, Error = 0x5D, Seen = 0x5E, Format = 0x5F };
    const uint32_t channel = c->r[3], to = c->r[4], room = c->r[5];
    c->r[3] = 0;
    if (!to || !room) return;
    memset(ppc_ptr(to), 0, kReport);
    if (!channel && g_on_step) g_on_step();
    if (channel) return st8(to + Extension, kNoExtension), st8(to + Error, (uint8_t)kNoRemote);

    RemoteState& s = state();
    const uint64_t time = now(c), sample = time * kSamplesPerSecond / kTicksPerSecond;
    const uint32_t samples = (uint32_t)std::clamp<uint64_t>(sample - s.sampled, 1, 16);
    s.sampled = sample;
    const input::Remote remote = g_player ? g_player(time) : input::Remote();
    g_stick[0] = remote.stick_x, g_stick[1] = remote.stick_y;
    float push = 0;
    if (remote.shake && (!s.shake_held || !shaking(sample, push))) s.shaken = sample + 1;  // again and again while it is held
    s.shake_held = remote.shake;
    const float x = s.x, y = s.y;
    const uint32_t reports = std::min(samples, room);
    for (uint32_t older = samples; older-- > 0;) {
        push = 0;
        shaking(sample - older, push);
        take_sample(remote.acceleration, push);
        if (older >= reports) continue;
        const uint32_t report = to + older * kReport;
        memset(ppc_ptr(report), 0, kReport);
        const float* a = s.acceleration;
        for (uint32_t i = 0; i < 3; i++) stf32(report + Acceleration + 4 * i, a[i]);
        stf32(report + Size, length(a[0], a[1], a[2]));
        stf32(report + Change, s.change);
        stf32(report + Upright, s.upright[0]), stf32(report + Upright + 4, s.upright[1]);
    }
    const bool pointed = s.points;
    s.points = remote.pointing && s.sees;
    if (s.points) s.x = remote.x * kEdge, s.y = remote.y * kEdge;

    const uint32_t held = remote.buttons & input::kButtons, pressed = held & ~s.held, released = s.held & ~held;
    s.held = held;
    st32(to + Held, held | repeat(held, pressed, released, samples)), st32(to + Pressed, pressed), st32(to + Released, released);
    if (s.points && pointed) stf32(to + Moved, s.x - x), stf32(to + Moved + 4, s.y - y), stf32(to + Speed, length(s.x - x, s.y - y));
    for (uint32_t i = 0; i < reports; i++) {
        const uint32_t report = to + i * kReport;
        if (i) st32(report + Held, held);
        stf32(report + Position, s.x), stf32(report + Position + 4, s.y);
        stf32(report + Horizon, 1), stf32(report + Distance, 1);
        st8(report + Seen, s.points ? 2 : 0);  // both ends of the sensor bar
        st8(report + Format, 5);               // buttons, acceleration and pointer
    }
    c->r[3] = reports;
}

// WPADProbe(channel, where to put the kind of the extension)
void probe(Cpu* c) {
    const bool first = c->r[3] == 0;
    if (c->r[4]) st32(c->r[4], first ? 0 : kNoExtension);
    c->r[3] = first ? 0 : (uint32_t)kNoRemote;
}

void see(Cpu* c) { if (!c->r[3]) state().sees = true; }
void see_nothing(Cpu* c) { if (!c->r[3]) state().sees = false; }
void does_see(Cpu* c) { c->r[3] = c->r[3] == 0 && state().sees; }
void motor_allowed(Cpu* c) { c->r[3] = 1; }

// WPADGetInfoAsync(channel, where to, callback): the battery is full. The library's own calls back at once, too, when it
// has no Remote to ask. The game asks before the choice of the save file.
void info(Cpu* c) {
    enum : uint32_t { Pointer = 0, Battery = 0x14, Size = 0x18 };
    const uint32_t channel = c->r[3], to = c->r[4], callback = c->r[5], lr = c->lr, result = channel ? (uint32_t)kNoRemote : 0;
    if (!channel) memset(ppc_ptr(to), 0, Size), st32(to + Pointer, state().sees), st8(to + Battery, 4);
    if (callback) {
        c->r[4] = result;
        call_game(c, callback);
        c->lr = lr;
    }
    c->r[3] = result;
}

// WPADControlMotor(channel, on)
void motor(Cpu* c) {
    const bool on = c->r[4] != 0;
    if (c->r[3] || on == state().motor) return;
    state().motor = on;
    trace(c, "motor", on);
    if (g_on_motor) g_on_motor(on);
}

// KPADSetBtnRepeat(channel, delay, pulse), in seconds
void set_repeat(Cpu* c) {
    if (c->r[3]) return;
    const auto samples = [](double seconds) { return (uint32_t)std::max(0.0, seconds * kSamplesPerSecond + 0.5); };
    state().repeat_delay = samples(c->f[1].ps0), state().repeat_pulse = samples(c->f[2].ps0);
}

// KPADSetAccParam(channel, radius, sensitivity)
void set_smoothing(Cpu* c) {
    if (!c->r[3]) state().radius = (float)c->f[1].ps0, state().sensitivity = (float)c->f[2].ps0;
}

}  // namespace

const std::vector<RemoteFunction> kRemoteFunctions = {
    {"KPADRead", read}, {"KPADEnableDPD", see}, {"KPADDisableDPD", see_nothing}, {"KPADSetBtnRepeat", set_repeat}, {"KPADSetAccParam", set_smoothing},
    {"WPADProbe", probe}, {"WPADIsDpdEnabled", does_see}, {"WPADGetInfoAsync", info}, {"WPADControlMotor", motor}, {"WPADIsMotorEnabled", motor_allowed}};

void remote_start() {
    state() = RemoteState();
    state().acceleration[1] = -1, state().upright[0] = 1, state().sensitivity = 1;
}

}  // namespace console
