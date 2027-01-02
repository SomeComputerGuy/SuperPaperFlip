#include "audio_queue.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "audio_out.h"

namespace audio {
namespace {

constexpr int kCapacity = 1 << 15;  // frames (~680 ms)

int16_t g_ring[kCapacity * 2];
std::atomic<uint32_t> g_read{0}, g_write{0};
std::atomic<bool> g_flush{false};   // consumer skips everything queued
std::atomic<bool> g_quiet{false};   // consumer fades out and stays silent ...
std::atomic<bool> g_silent{false};  // ... which it has done
constexpr uint32_t kFade = 240;     // frames (5 ms): each start, end and jump of the sound, so that it does not click
bool g_playing = false;             // consumer only: false until the queue is as full as it should be
std::atomic<float> g_gain{1.0f};
std::atomic<float> g_boost{1.0f};
std::atomic<bool> g_muted{false}, g_mono{false};
constexpr float kCeiling = 31000.0f;
constexpr float kRelease = 2.1e-4f;
float g_limit = 1.0f;
float g_volume = 1.0f;  // consumer only: the last one; a new one comes within a fade

std::atomic<uint64_t> g_gaps{0}, g_dropped{0};

FILE* g_dump = nullptr;
uint32_t g_dump_frames = 0;

void write_wav_header() {
    uint32_t data = g_dump_frames * 4;
    uint8_t h[44];
    auto u32 = [&](int o, uint32_t v) { memcpy(h + o, &v, 4); };
    auto u16 = [&](int o, uint16_t v) { memcpy(h + o, &v, 2); };
    memcpy(h, "RIFF", 4);
    u32(4, 36 + data);
    memcpy(h + 8, "WAVEfmt ", 8);
    u32(16, 16);
    u16(20, 1);
    u16(22, 2);
    u32(24, kRate);
    u32(28, kRate * 4);
    u16(32, 4);
    u16(34, 16);
    memcpy(h + 36, "data", 4);
    u32(40, data);
    long pos = ftell(g_dump);
    fseek(g_dump, 0, SEEK_SET);
    fwrite(h, 1, 44, g_dump);
    fseek(g_dump, pos, SEEK_SET);
    fflush(g_dump);
}

}  // namespace

namespace queue {

void init() {
    if (const char* p = getenv("SUPERPAPERFLIP_AUDIO_DUMP")) {
        g_dump = fopen(p, "wb");
        if (g_dump) {
            write_wav_header();
            fseek(g_dump, 44, SEEK_SET);
        }
    }
    if (const char* v = getenv("SUPERPAPERFLIP_AUDIO_VOLUME")) { float e = (float)atof(v); g_gain = std::isfinite(e) ? std::clamp(e, 0.0f, 1.0f) : 1.0f; }
}

void pull(int16_t* out, int frames) {
    uint32_t r = g_read.load(std::memory_order_relaxed), w = g_write.load(std::memory_order_acquire);
    const bool skips = g_flush.exchange(false);
    if (skips && !g_playing) r = w;
    const uint32_t avail = w - r, wanted = (uint32_t)frames, target = (uint32_t)target_frames();
    const bool quiet = g_quiet, stops = quiet || skips;
    const bool starts = !g_playing && !stops && avail >= target;
    g_playing |= starts;
    const bool ends = g_playing && (stops || avail < wanted + kFade);
    const uint32_t n = !g_playing ? 0 : std::min({avail, wanted, stops ? kFade : wanted});
    // far too much, as after a device that stood still: goes on at the usual delay
    const uint32_t left = std::max(target, wanted + kFade);
    const uint32_t skip = g_playing && !ends && avail > std::max(3 * target, left) ? avail - left : 0;
    const uint32_t fade = std::min(n, kFade);
    for (uint32_t i = 0; i < n; i++) {
        const int16_t* now = g_ring + ((r + i) & (kCapacity - 1)) * 2;
        const int16_t* then = g_ring + ((r + i + skip) & (kCapacity - 1)) * 2;
        const float in = i < fade ? (i + 1) / (float)fade : 1;
        const float level = std::min(starts ? in : 1, ends && n - i <= fade ? (n - i - 1) / (float)fade : 1);
        for (int side = 0; side < 2; side++) out[i * 2 + side] = (int16_t)((then[side] * in + now[side] * (1 - in)) * level);
    }
    if (g_mono.load(std::memory_order_relaxed))
        for (uint32_t i = 0; i < n; i++) out[i * 2] = out[i * 2 + 1] = (int16_t)((out[i * 2] + out[i * 2 + 1]) / 2);
    if (ends) g_playing = false, g_gaps += !stops;
    g_silent = quiet && !g_playing;
    const float volume = g_muted.load(std::memory_order_relaxed) ? 0 : g_gain.load(std::memory_order_relaxed);
    const float boost = g_boost.load(std::memory_order_relaxed);
    if (starts) g_volume = volume;
    const auto volume_at = [&](uint32_t i) { return i < fade ? g_volume + (volume - g_volume) * (float)(i + 1) / (float)fade : volume; };
    if (boost != 1.0f) {
        for (uint32_t i = 0; i < n; i++) {
            const float gain = volume_at(i) * boost;
            float l = out[i * 2] * gain, r = out[i * 2 + 1] * gain;
            float peak = std::max(std::fabs(l), std::fabs(r));
            g_limit = std::min(peak > kCeiling ? kCeiling / peak : 1.0f, g_limit + (1.0f - g_limit) * kRelease);
            out[i * 2] = (int16_t)(l * g_limit);
            out[i * 2 + 1] = (int16_t)(r * g_limit);
        }
    } else if (volume != 1.0f || g_volume != 1.0f)
        for (uint32_t i = 0; i < n * 2; i++) out[i] = (int16_t)(out[i] * volume_at(i / 2));
    g_volume = volume;
    memset(out + n * 2, 0, (wanted - n) * 4);
    g_read.store(skips ? w : r + skip + n, std::memory_order_release);
}

void dump(const int16_t* stereo, int frames) {
    if (g_dump) {
        fwrite(stereo, 4, frames, g_dump);
        g_dump_frames += frames;
        if (g_dump_frames % kRate < (uint32_t)frames) write_wav_header();  // keep the file valid about once a second
    }
}

void put(const int16_t* stereo, int frames) {
    uint32_t w = g_write.load(std::memory_order_relaxed), r = g_read.load(std::memory_order_acquire);
    if (w - r + frames > kCapacity) {  // device stalled: drop rather than overwrite
        g_dropped += frames;
        return;
    }
    if (frames > 0) {
        uint32_t start = w & (kCapacity - 1);
        uint32_t first = std::min<uint32_t>((uint32_t)frames, kCapacity - start);
        memcpy(g_ring + start * 2, stereo, first * 4);
        if ((uint32_t)frames > first) memcpy(g_ring, stereo + first * 2, ((uint32_t)frames - first) * 4);
    }
    g_write.store(w + frames, std::memory_order_release);
}

void set_quiet(bool quiet) {
    g_silent = false;
    g_quiet = quiet;
    for (int i = 0; quiet && !g_silent && i < 20; i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
}

int size() { return (int)(g_write.load(std::memory_order_acquire) - g_read.load(std::memory_order_acquire)); }

}  // namespace queue

void flush() { g_flush = true; }

void stats(uint64_t& gaps, uint64_t& dropped) {
    gaps = g_gaps;
    dropped = g_dropped;
}

void set_volume(int percent) {
    const float part = (float)std::clamp(percent, 0, 100) / 100;
    g_gain = part * part;
}

void set_muted(bool on) { g_muted = on; }

void set_mono(bool on) { g_mono = on; }

void set_boost_db(int db) { g_boost = std::pow(10.0f, std::clamp(db, 0, 15) / 20.0f); }

}  // namespace audio
