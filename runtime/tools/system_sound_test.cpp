// SPDX-License-Identifier: MPL-2.0
// The mixer with voices whose result is known, and the way from the game's samples to a device whose clock is a little off.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

#include "audio_out.h"
#include "audio_queue.h"
#include "audio_rate.h"
#include "disc/partition.h"
#include "setup_songs.h"
#include "system/sound_mixer.h"
#include "system_test.h"

// the device: takes what is in the queue
namespace audio {
int target_frames() { return kRate * 60 / 1000; }
int buffered_frames() { return queue::size(); }
void push(const int16_t* pairs, int count) { queue::put(pairs, count); }
}  // namespace audio

namespace {

constexpr uint32_t kList = 0x80100000, kSetUp = 0x80100100, kVoice = 0x80100200, kSamples = 0x80101000, kSurround = 0x80102000, kOut = 0x80103000;

void put16(uint32_t at, std::initializer_list<uint32_t> words) {
    for (uint32_t w : words) st16(at, (uint16_t)w), at += 2;
}

void voices() {
    using namespace console;
    new_console();
    MixerState s;
    mixer_start(s);
    put16(kList, {0, kSetUp >> 16, kSetUp & 0xFFFF, 4, kVoice >> 16, kVoice & 0xFFFF, 0xB, 0x8000, kSurround >> 16, kSurround & 0xFFFF, kOut >> 16, kOut & 0xFFFF, 0xE});
    // 100 samples of 16 bits, once, not resampled, on the left at full volume and on the right at a quarter
    const uint32_t first = (kSamples & 0x3FFFFFFF) / 2, last = first + 99;
    for (uint32_t i = 0; i < 100; i++) st16(kSamples + 2 * i, (uint16_t)(i * 300 - 9000));
    put16(kVoice + 8, {2, 0, 0, 3, 1, 0, 0x8000, 0, 0x2000, 0});
    put16(kVoice + 0x6A, {0x8000, 0, 0, 0xA, first >> 16, first & 0xFFFF, last >> 16, last & 0xFFFF, first >> 16, first & 0xFFFF});
    put16(kVoice + 0x9E, {0x800, 0, 0, 0, 1, 0});
    mix(s, kList, 26);
    bool same = true;
    for (int i = 0; i < 96; i++) same &= (int16_t)ld16(kOut + 4 * i + 2) == i * 300 - 9000 && (int16_t)ld16(kOut + 4 * i) == (i * 300 - 9000) >> 2;
    check(same && ld16(kVoice + 0x10) == 1 && ld32(kVoice + 0x7A) == first + 96, "a voice comes out as it lies in memory");
    mix(s, kList, 26);
    same = (int16_t)ld16(kOut + 4 * 3 + 2) == 99 * 300 - 9000;
    for (int i = 4; i < 96; i++) same &= ld32(kOut + 4 * i) == 0;
    check(same && ld16(kVoice + 0x10) == 0 && ld32(kVoice + 0x7A) == first, "at its end it stops, and its place is that of the loop");
    const auto left = [&](bool music) {  // of the first sample but one, -8700
        put16(kVoice + 0x10, {1, music}), put16(kVoice + 0x7A, {first >> 16, first & 0xFFFF});
        mix(s, kList, 26);
        return (int16_t)ld16(kOut + 4 + 2);
    };
    set_effects_volume(50);
    const bool effects = left(false) == -2175 && left(true) == -8700;
    set_effects_volume(100), set_music_volume(0);
    const bool music = left(false) == -8700 && left(true) == 0;
    set_music_volume(100);
    check(effects && music && left(true) == -8700, "the music and all other sounds have a volume of their own");
}

// The game brings a portion each 1/60 s; the device takes 480 at a time and is 0.1 % too fast.
void device() {
    using namespace audio;
    constexpr double kTone = 1000, kSeconds = 60;
    std::vector<float> heard;
    uint64_t made = 0, gaps = 0, gaps_before = 0, dropped = 0;
    double taken = 0;
    for (int field = 0; field < 60 * kSeconds; field++) {
        const bool late = field >= 1800 && field < 1812;  // the game stands still for 0.2 s
        for (int i = 0; !late && i < 534; i += 89) {
            int16_t pairs[89][2];
            for (auto& p : pairs) p[0] = p[1] = (int16_t)(16000 * std::sin(2 * 3.14159265358979 * kTone * (double)made++ / 32040));
            play(pairs[0], 89, 32040);
        }
        if (field == 1700) stats(gaps_before, dropped);
        for (taken += 48048 / 60.0; taken >= 480; taken -= 480) {
            int16_t out[480][2];
            queue::pull(out[0], 480);
            for (auto& o : out) heard.push_back(o[0]);
        }
    }
    stats(gaps, dropped);
    float jump = 0;
    for (size_t i = 1; i < heard.size(); i++) jump = std::max(jump, std::fabs(heard[i] - heard[i - 1]));
    const float steepest = 16000 * 2 * 3.1416f * (float)kTone / 48000;
    check(gaps_before == 0 && gaps == 1 && dropped == 0 && jump < steepest * 1.03f, "a device with another clock hears no gaps and no jumps");
    const int left = queue::size();
    check(left > target_frames() / 2 && left < target_frames() * 3 / 2, "and the delay stays the same");

    // the middle of what is queued, away from the fades
    const auto sides = [](bool mono) {
        flush(), set_mono(mono);
        int16_t out[480][2];
        queue::pull(out[0], 480);
        const std::vector<int16_t> apart = [] {
            std::vector<int16_t> v;
            for (int i = 0; i < 2 * target_frames() + 960; i++) v.push_back(9000), v.push_back(-3000);
            return v;
        }();
        queue::put(apart.data(), (int)apart.size() / 2);
        for (int i = 0; i < 2; i++) queue::pull(out[0], 480);
        set_mono(false);
        return std::pair(out[240][0], out[240][1]);
    };
    // while the sound plays at a steady level: what is queued is dropped, and the sound switched off, without a click
    const auto steepest_step = [](auto change) {
        flush();
        int16_t out[480][2];
        queue::pull(out[0], 480), queue::pull(out[0], 480);
        const std::vector<int16_t> level(2 * (2 * target_frames() + 1920), 9000);
        queue::put(level.data(), (int)level.size() / 2);
        queue::pull(out[0], 480), queue::pull(out[0], 480);
        int before = out[479][0], most = before == 9000 ? 0 : 1 << 16;
        change();
        for (int i = 0; i < 2; i++) {
            queue::pull(out[0], 480);
            for (const auto& o : out) most = std::max(most, std::abs(o[0] - std::exchange(before, o[0])));
        }
        return before ? 1 << 16 : most;
    };
    const auto after_standstill = [](int piece) {
        flush();
        std::vector<int16_t> out(2 * piece), level(2 * 9600, 9000);
        queue::pull(out.data(), 480);
        queue::put(level.data(), 9600);
        queue::pull(out.data(), piece);
        const bool whole = out[2 * piece - 1] == 9000 && queue::size() >= 0;
        uint64_t gaps = 0, before = 0, dropped = 0;
        stats(gaps, before);
        queue::put(level.data(), 9600);
        stats(gaps, dropped);
        return whole && dropped == before;
    };
    check(after_standstill(480) && after_standstill(3840) && after_standstill(5280), "a device that takes large pieces never gets ahead of the game");
    check(steepest_step([] { flush(); }) < 100, "a jump to a save state fades the sound out");
    check(steepest_step([] { set_muted(true); }) < 100, "switching it off, too");
    set_muted(false);
    check(sides(false) == std::pair<int16_t, int16_t>(9000, -3000) && sides(true) == std::pair<int16_t, int16_t>(3000, 3000), "in mono both sides play both");
}

}  // namespace

// R and L on the page that prepares the game
class SomeSongs : public disc::Partition {
public:
    SomeSongs(std::initializer_list<const char*> names) {
        for (const char* name : names) parts_[parts_.size() * 64] = {std::string("sound/") + name + ".brstm", 32};
    }

protected:
    bool read_part(uint64_t, const Part&, uint32_t, uint32_t, uint8_t*) override { return false; }
};
static void songs() {
    using namespace setup_songs;
    constexpr uint64_t kSecond = 22050;
    const SomeSongs some{"map_stg1_1_44k_e_lp", "map_stg2_1_e3_44k_lp", "map_100f_44k_lp"};  // others are not on this disc
    const int first = after(some, -1), second = after(some, first), last = after(some, second);
    check(first >= 0 && first < second && second < last && after(some, last) == first, "the songs that are on the disc follow each other, round and round");
    check(step(some, first, true, 0) == second && step(some, last, true, 100 * kSecond) == first, "R: the next song");
    check(step(some, second, false, 2 * kSecond) == first && step(some, first, false, 0) == last, "L, early in a song: the one before");
    check(step(some, second, false, 3 * kSecond) == second, "L, later: the same from its start");
    const SomeSongs one{"map_stg2_1_e3_44k_lp"}, none{};
    check(step(one, second, true, 0) == second && step(one, second, false, 0) == second, "with a single song it is always that one");
    check(after(none, -1) < 0 && step(none, first, true, 0) < 0 && step(none, first, false, 0) < 0, "a disc without songs has none");
    const auto is = [](Place p, int song, uint64_t at) { return p.song == song && p.at == at; };
    check(is(heard({5, 1000}, {4, 9000}, 300), 5, 700) && is(heard({5, 1000}, {4, 9000}, 1000), 5, 0), "the song that is decoded is heard, a little later");
    check(is(heard({5, 1000}, {4, 9000}, 1500), 4, 8500) && is(heard({5, 0}, {4, 9000}, 1), 4, 8999), "the one before is heard to its end");
    check(is(heard({5, 1000}, {-1, 0}, 1500), 5, 0) && is(heard({5, 0}, {4, 200}, 900), 4, 0), "nothing is heard before it began");
}

void sound_tests() {
    voices();
    device();
    songs();
}
