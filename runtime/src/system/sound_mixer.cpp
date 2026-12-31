// Copyright 2008 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
//
// From Dolphin 2606: Core/HW/DSPHLE/UCodes/AXWii.cpp, AX.cpp, AX.h, AXVoice.h and AXStructs.h, Core/DSP/DSPAccelerator.cpp and
// HashEctor of Common/Hash.cpp. Changed for SuperPaperFlip in 2026: only the one program that this game has is left (Dolphin's
// 347112BA), all in one file, without classes; the twelve sums and their volumes are tables; what does not change within a
// voice is decided once per voice and not once per sample.
#include "sound_mixer.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <cstring>

#include "../guest_map.h"
#include "../runtime.h"

namespace console {

namespace {

constexpr uint32_t kFrames = kMixedFrames, kRemoteFrames = 18;  // the Remote's speaker plays 6000 a second
constexpr int kBusses = 4;     // the sound itself, and three that the game changes (echo) and gives back
constexpr int16_t kWeights[3][128][4] = {
#include "sound_weights.inc"
};

// ---- memory

uint8_t* memory(uint32_t address, uint32_t size) {
    using namespace guestmap;
    address &= 0x3FFFFFFF;
    if (address >= 0x10000000 ? address - 0x10000000 > kMem2Size - size : address > kTextSize - size) fatal("the sound list has the address %08X", address);
    return ppc_ptr(kTextBase | address);
}

int16_t swap(int16_t v) { return (int16_t)__builtin_bswap16((uint16_t)v); }
int32_t swap(int32_t v) { return (int32_t)__builtin_bswap32((uint32_t)v); }

template <class T>
void copy_swapped(void* to, const void* from, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; i += sizeof(T)) {
        T v;
        memcpy(&v, (const uint8_t*)from + i, sizeof v);
        v = swap(v);
        memcpy((uint8_t*)to + i, &v, sizeof v);
    }
}
void load(int32_t* to, uint32_t from) { copy_swapped<int32_t>(to, memory(from, kFrames * 4), kFrames * 4); }
void store(uint32_t to, const int32_t* from) { copy_swapped<int32_t>(memory(to, kFrames * 4), from, kFrames * 4); }

int16_t clamp16(int64_t v) { return (int16_t)std::clamp<int64_t>(v, -0x8000, 0x7FFF); }

// ---- a voice, as it lies in memory

struct Pair { uint16_t high, low; uint32_t value() const { return (uint32_t)high << 16 | low; } };
struct Volume { uint16_t now, change; };
struct LowPass { uint16_t on; int16_t before; uint16_t a0; int16_t b0; };
struct Biquad { uint16_t on; int16_t x1, x2, y1, y2, b0, b1, b2, a1, a2; };

struct Voice {
    Pair next, self;
    uint16_t resampling;  // Resampling
    uint16_t weights;
    Pair sums;            // which it goes to
    uint16_t runs, stream;
    Volume sides[kBusses][2], surround[kBusses];
    uint16_t delay[7];    // between left and right, not made here
    int16_t last[3][kBusses];  // sample that went into each sum: left, right, surround
    uint16_t volume, volume_change;
    uint16_t loops, format;
    Pair loop, end, place;
    int16_t coefficients[16];
    int16_t gain;
    uint16_t scale;
    int16_t y1, y2;
    Pair step;
    uint16_t fraction;
    int16_t before[4];
    uint16_t loop_scale;
    int16_t loop_y1, loop_y2;
    LowPass low_pass;
    Biquad biquad;
    uint16_t remote, remote_sums;
    Volume remote_volume[8];
    int16_t remote_last[2][4];
    uint16_t remote_fraction;
    int16_t remote_before[4];
    union {
        uint16_t on;      // 2: biquad
        LowPass low_pass;
        Biquad biquad;
    } remote_filter;
    uint16_t unused[2];
};
static_assert(offsetof(Voice, delay) == 0x44 && offsetof(Voice, format) == 0x70 && offsetof(Voice, remote) == 0xD6 && sizeof(Voice) == 0x12C);

enum Resampling : uint16_t { kWeighted = 0, kLinear = 1 };  // others: none

struct Sums {
    int32_t bus[kBusses][3][kFrames];  // left, right, surround
    int32_t remote[8][kRemoteFrames];  // four Remotes, two each
};

// ---- the part of the sound processor that reads samples

class Reader {
public:
    explicit Reader(Voice& v) : v_(v), loop_(v.loop.value() & 0x3FFFFFFF), end_(v.end.value() & 0x3FFFFFFF), at_(v.place.value() & 0xBFFFFFFF), scale_(v.scale & 0x7F) {}
    ~Reader() {
        v_.place = {(uint16_t)(at_ >> 16), (uint16_t)at_};
        v_.scale = scale_;
    }

    int16_t next() {
        if (stopped_) return 0;
        const int32_t c1 = v_.coefficients[(scale_ >> 4) * 2], c2 = v_.coefficients[(scale_ >> 4) * 2 + 1];
        int16_t sample;
        uint32_t step = 2;
        if ((v_.format >> 2 & 3) == 0) {  // ADPCM
            int32_t raw = read() & 15;
            if (raw >= 8) raw -= 16;
            sample = clamp16((int32_t)(1 << (scale_ & 15)) * raw + ((0x400 + c1 * v_.y1 + c2 * v_.y2) >> 11));
            at_++;
            // at these two ends the chip does not notice the loop
            if ((end_ & 15) == 0 && at_ == end_) at_ = loop_ + 1;
            else if ((end_ & 15) == 1 && at_ == end_ - 1) at_ = loop_;
            else if (!(at_ & 15)) {
                scale_ = byte((at_ & ~15u) >> 1) & 0x7F;
                at_ += 2, step += 2;
            }
        } else {
            const int shift = (v_.format >> 4 & 3) == 0 ? 11 : (v_.format >> 4 & 3) == 2 ? 16 : 0;
            sample = (int16_t)(((int32_t)v_.gain * read() >> shift) + (c1 * v_.y1 >> shift) + (c2 * v_.y2 >> shift));
            at_++;
        }
        v_.y2 = v_.y1, v_.y1 = sample;
        if (at_ == end_ + step - 1) end();
        return sample;
    }

private:
    static uint8_t byte(uint32_t at) {
        using namespace guestmap;
        at &= 0x3FFFFFFF;
        const bool there = at >= 0x10000000 ? at - 0x10000000 < kMem2Size : at < kTextSize;
        return there ? ld8(kTextBase | at) : 0;
    }
    int16_t read() const {
        switch (v_.format & 3) {
        case 0: return at_ & 1 ? byte(at_ >> 1) & 15 : byte(at_ >> 1) >> 4;
        case 1: return byte(at_);
        case 2: return (int16_t)(byte(at_ * 2) << 8 | byte(at_ * 2 + 1));
        default: return 0;
        }
    }
    void end() {
        at_ = loop_;
        if (!v_.loops) {
            v_.runs = 0, stopped_ = true;
            return;
        }
        scale_ = v_.loop_scale & 0x7F;
        if (v_.stream != 1) v_.y1 = v_.loop_y1, v_.y2 = v_.loop_y2;
    }

    Voice& v_;
    const uint32_t loop_, end_;
    uint32_t at_;
    uint16_t scale_;
    bool stopped_ = false;
};

// ---- resampling, filters, adding

// `step`: input samples for each output sample, with 16 bits of fraction. Returns the fraction where it ends.
template <class Next>
uint16_t resample(Next&& next, int16_t* out, uint32_t count, int16_t before[4], uint32_t at, uint32_t step, uint16_t how, const int16_t (*weights)[4]) {
    if (how > kLinear) {
        for (uint32_t i = 0; i < count; i++) out[i] = next();
        memcpy(before, out + count - 4, 8);
        return (uint16_t)at;
    }
    int32_t s0 = before[0], s1 = before[1], s2 = before[2], s3 = before[3];
    for (uint32_t i = 0; i < count; i++) {
        for (at += step; at >= 0x10000; at -= 0x10000) s0 = s1, s1 = s2, s2 = s3, s3 = next();
        if (how == kWeighted) {
            const int16_t* w = weights[at >> 9];
            out[i] = clamp16(((int64_t)s0 * w[0] + (int64_t)s1 * w[1] + (int64_t)s2 * w[2] + (int64_t)s3 * w[3]) >> 15);
        } else {
            out[i] = at ? (int16_t)((int64_t)(s0 * (int64_t)(0x10000 - at) + s1 * (int64_t)at) >> 16) : (int16_t)s0;
        }
    }
    before[0] = (int16_t)s0, before[1] = (int16_t)s1, before[2] = (int16_t)s2, before[3] = (int16_t)s3;
    return (uint16_t)at;
}

void filter(int16_t* samples, uint32_t count, LowPass& f) {
    for (uint32_t i = 0; i < count; i++) f.before = samples[i] = clamp16((f.a0 * (int32_t)samples[i] + f.b0 * (int32_t)f.before) >> 15);
}

void filter(int16_t* samples, uint32_t count, Biquad& f) {
    for (uint32_t i = 0; i < count; i++) {
        const int16_t x = samples[i];
        int64_t sum = (int64_t)(f.b0 * (int32_t)x) + f.b1 * (int32_t)f.x1 + f.b2 * (int32_t)f.x2 + f.a1 * (int32_t)f.y1 + f.a2 * (int32_t)f.y2;
        sum *= 4;
        sum += sum & 0x10000 ? 0x8000 : 0x7FFF;  // to the nearest, half to the even one
        f.x2 = f.x1, f.y2 = f.y1;
        f.x1 = x, f.y1 = samples[i] = clamp16(sum >> 16);
    }
}

void add(int32_t* sum, const int16_t* samples, uint32_t count, Volume& volume, bool changes, int16_t& last) {
    const uint16_t start = volume.now, change = changes ? volume.change : 0;
    const auto at = [&](uint32_t i) { return std::clamp((int32_t)samples[i] * (uint16_t)(start + i * change) >> 15, -0x8000, 0x7FFF); };
    for (uint32_t i = 0; i < count; i++) sum[i] += at(i);
    last = (int16_t)at(count - 1);
    volume.now = (uint16_t)(start + count * change);
}

std::atomic<int32_t> g_music{0x8000}, g_effects{0x8000};  // 0x8000: as in the game

int32_t gain(int percent) {
    const int32_t part = std::clamp(percent, 0, 100);
    return part * part * 0x8000 / 10000;  // as audio::set_volume()
}

void mix_voice(Voice& v, Sums& sums) {
    if (v.runs != 1) return;
    const auto weights = kWeights[std::min<uint16_t>(v.weights, 2)];
    int16_t samples[kFrames];
    {
        Reader reader(v);
        v.fraction = resample([&] { return reader.next(); }, samples, kFrames, v.before, v.fraction, v.step.value(), v.resampling, weights);
    }
    for (int16_t& s : samples) {
        s = clamp16((int32_t)s * v.volume >> 15);
        v.volume += v.volume_change;
    }
    // the game reads its music from the disc while it plays, and has all other sounds in its memory
    if (const int32_t own = v.stream == 1 ? g_music : g_effects; own != 0x8000)
        for (int16_t& s : samples) s = (int16_t)(s * own >> 15);
    if (v.low_pass.on) filter(samples, kFrames, v.low_pass);
    if (v.biquad.on) filter(samples, kFrames, v.biquad);

    memset(v.last, 0, sizeof v.last), memset(v.remote_last, 0, sizeof v.remote_last);
    constexpr int kFirstBit[kBusses] = {0, 16, 21, 26};
    for (int b = 0; b < kBusses; b++) {
        const uint32_t on = v.sums.value() >> kFirstBit[b];  // left, right, both with a change, surround, surround with a change
        if (on & 5) add(sums.bus[b][0], samples, kFrames, v.sides[b][0], on & 4, v.last[0][b]);
        if (on & 6) add(sums.bus[b][1], samples, kFrames, v.sides[b][1], on & 4, v.last[1][b]);
        if (on & 24) add(sums.bus[b][2], samples, kFrames, v.surround[b], on & 16, v.last[2][b]);
    }

    if (!v.remote) return;
    if (v.remote_filter.on == 2) filter(samples, kFrames, v.remote_filter.biquad);
    else if (v.remote_filter.on) filter(samples, kFrames, v.remote_filter.low_pass);
    int16_t slow[kRemoteFrames];
    const int16_t* from = samples;
    v.remote_fraction = resample([&] { return *from++; }, slow, kRemoteFrames, v.remote_before, v.remote_fraction, 0x55555, kWeighted, weights);
    for (int i = 0; i < 8; i++)
        if (const uint32_t on = v.remote_sums >> 2 * i & 3) add(sums.remote[i], slow, kRemoteFrames, v.remote_volume[i], on & 2, v.remote_last[i & 1][i / 2]);
}

// ---- the commands

// The volume goes over to the new one within the list.
struct Ramp {
    int32_t at[kFrames];
    Ramp(uint16_t& last, uint16_t next) {
        float v = last;
        for (int32_t& a : at) a = (uint16_t)(v += (next - last) / (float)kFrames);
        last = next;
    }
};

void set_up(Sums& sums, uint32_t values) {
    uint16_t v[20][3];
    copy_swapped<int16_t>(v, memory(values, sizeof v), sizeof v);
    const auto start = [&](int which, int32_t* sum, uint32_t count) {
        const int32_t first = (int32_t)((uint32_t)v[which][0] << 16 | v[which][1]);
        for (uint32_t i = 0; i < count; i++) sum[i] = first ? first + (int32_t)i * (int16_t)v[which][2] : 0;
    };
    for (int i = 0; i < 12; i++) start(i, sums.bus[i / 3][i % 3], kFrames);
    for (int i = 0; i < 8; i++) start(12 + i, sums.remote[i], kRemoteFrames);
}

void mix_voices(Sums& sums, uint32_t voice) {
    // more voices than the library has (96) means that the list runs in a circle
    for (int count = 0; voice && count < 1000; count++) {
        uint8_t* const place = memory(voice, sizeof(Voice));
        Voice v;
        copy_swapped<int16_t>(&v, place, sizeof v);
        mix_voice(v, sums);
        copy_swapped<int16_t>(place, &v, sizeof v);
        voice = v.next.value();
    }
}

void add_returned(int32_t* sum, const int32_t* samples, const Ramp& volume) {
    for (uint32_t i = 0; i < kFrames; i++) sum[i] += (int32_t)((int64_t)samples[i] * volume.at[i] >> 15);
}

// The game gets the sum of a bus, and what it made of the one before is added.
void exchange(Sums& sums, int bus, uint32_t to, uint32_t from, const Ramp& volume) {
    int32_t samples[kFrames];
    for (int i = 0; to && i < 3; i++) store(to + i * kFrames * 4, sums.bus[bus][i]);
    for (int i = 0; i < 3; i++) {
        load(samples, from + i * kFrames * 4);
        add_returned(sums.bus[0][i], samples, volume);
    }
}

// The same for sound with four channels; bus 3 takes the additional ones.
void exchange_four(Sums& sums, int bus, const uint32_t places[6], const Ramp& volume) {
    for (int i = 0; i < 3; i++) store(places[0] + i * kFrames * 4, sums.bus[bus][i]);
    store(places[1], sums.bus[3][bus]);
    int32_t* const to[] = {sums.bus[0][0], sums.bus[0][1], sums.bus[0][2], sums.bus[3][0]};
    for (int i = 0; i < 4; i++) {
        load(sums.bus[bus][0], places[2 + i]);
        add_returned(to[i], sums.bus[bus][0], volume);
    }
}

// Makes everything softer for a while when it gets too loud, along curves that the game has.
void compress(MixerState& s, Sums& sums, uint16_t limit, uint16_t release, uint32_t curves) {
    constexpr uint32_t kAttackCurves = 11;
    bool loud = false;
    for (int side = 0; side < 2; side++)
        for (const int32_t v : sums.bus[0][side]) loud |= std::abs(v) > limit;
    uint32_t curve;
    if (loud) curve = s.compressor, s.compressor = release;
    else if (s.compressor) curve = kAttackCurves + --s.compressor;
    else return;
    int16_t factor[kFrames];
    copy_swapped<int16_t>(factor, memory(curves + curve * sizeof factor, sizeof factor), sizeof factor);
    for (int side = 0; side < 2; side++)
        for (uint32_t i = 0; i < kFrames; i++) sums.bus[0][side][i] = (int32_t)((int64_t)sums.bus[0][side][i] * (uint16_t)factor[i] >> 15);
}

void output(const Sums& sums, uint32_t surround, uint32_t sides, const Ramp& volume, bool four) {
    store(surround, sums.bus[0][2]);
    if (four) store(surround + kFrames * 4, sums.bus[3][0]);
    int16_t pairs[kFrames][2];
    for (uint32_t i = 0; i < kFrames; i++)
        for (int side = 0; side < 2; side++) pairs[i][1 - side] = clamp16((int64_t)sums.bus[0][side][i] * volume.at[i] >> 15);
    copy_swapped<int16_t>(memory(sides, sizeof pairs), pairs, sizeof pairs);
}

}  // namespace

void set_music_volume(int percent) { g_music = gain(percent); }
void set_effects_volume(int percent) { g_effects = gain(percent); }

void mixer_start(MixerState& s) { s = {0x8000, {0x8000, 0x8000, 0x8000}, 0}; }

bool is_known_mixer(uint32_t address, uint32_t size) {
    if (size > 0x2000) return false;
    uint32_t sum = 0;
    const uint8_t* bytes = memory(address, size);
    for (uint32_t i = 0; i < size; i++) {
        sum ^= bytes[i];
        sum = sum << 3 | sum >> 29;
    }
    return sum == 0x347112BA;
}

void mix(MixerState& s, uint32_t list, uint32_t size) {
    static Sums sums;  // each list begins with setting them up
    uint16_t words[512];
    size = std::min<uint32_t>(size & ~1u, sizeof words);
    copy_swapped<int16_t>(words, memory(list, size), size);
    const uint16_t *at = words, *const end = words + size / 2;
    const auto word = [&]() -> uint16_t { return at < end ? *at++ : 0xFFFF; };
    const auto address = [&] { const uint32_t high = word(); return high << 16 | word(); };
    for (;;) {
        const uint16_t command = word();
        switch (command) {
        case 0x0: set_up(sums, address()); break;
        case 0x1: case 0x2: case 0x3: {  // a sum of its own for both sides, or with the left or the right one turned round
            const uint32_t from = address();
            int32_t samples[2][kFrames];
            load(samples[0], from), load(samples[1], command == 3 ? from + kFrames * 4 : from);
            for (uint32_t i = 0; i < kFrames; i++) {
                sums.bus[0][0][i] += command == 2 ? -samples[0][i] : samples[0][i];
                sums.bus[0][1][i] += command == 3 ? -samples[1][i] : samples[1][i];
            }
            break;
        }
        case 0x4: mix_voices(sums, address()); break;
        case 0x5: case 0x6: case 0x7: {
            const int bus = command - 4;
            const Ramp volume(s.returned_volume[bus - 1], word());
            const uint32_t to = address(), from = address();
            exchange(sums, bus, to, from, volume);
            break;
        }
        case 0x8: case 0x9: {
            const int bus = command - 7;
            const Ramp volume(s.returned_volume[bus - 1], word());
            uint32_t places[6];
            for (uint32_t& p : places) p = address();
            exchange_four(sums, bus, places, volume);
            break;
        }
        case 0xA: {
            const uint16_t limit = word(), release = word();
            compress(s, sums, limit, release, address());
            break;
        }
        case 0xB: case 0xC: {
            const Ramp volume(s.volume, word());
            const uint32_t surround = address(), sides = address();
            output(sums, surround, sides, volume, command == 0xC);
            break;
        }
        case 0xD:
            for (int i = 0; i < 8; i += 2) {
                int16_t samples[kRemoteFrames];
                for (uint32_t j = 0; j < kRemoteFrames; j++) samples[j] = clamp16(sums.remote[i][j]);
                copy_swapped<int16_t>(memory(address(), sizeof samples), samples, sizeof samples);
            }
            break;
        case 0xE: return;
        default: fatal("unknown command %X in the sound list at %08X", command, list);
        }
    }
}

}  // namespace console
