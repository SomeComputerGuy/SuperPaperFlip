// The game's sound archive is one of NintendoWare's (BRSAR). A sound of its menu is a wave (DSP ADPCM) in a file of waves (RWSD)
// in a group of files. After Paint Splash's MenuSounds.java, which reads the archive of the Wii U.
#include "menu_sounds.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

#include "runtime.h"

namespace menu_sounds {
namespace {

constexpr const char* kArchive = "sound/wiimario_snd.brsar";
constexpr const char* kNames[] = {"SE1_SYS_MENU_CURSOR_MOVE1", "SE1_SYS_MENU_DESIDE1", "SE1_SYS_MENU_CANCEL1", "SE1_SYS_MENU_CHANGE1", "SE1_SYS_MENU_OPEN1", "SE1_SYS_MENU_CLOSE1"};
static_assert(std::size(kNames) == kCount);
constexpr uint32_t kMostPart = 4 << 20, kMostSamples = 48000 * 10;
constexpr uint8_t kWaveSound = 3, kAdpcm = 2;
constexpr float kVolume = 0.4f;  // as for the songs (setup_songs.cpp)

// A part of the archive; everything outside it is an error.
struct Part {
    std::vector<uint8_t> bytes;

    const uint8_t* at(uint64_t from, uint64_t size) const {
        if (from + size > bytes.size()) throw std::runtime_error("something is outside");
        return bytes.data() + from;
    }
    uint32_t u8(uint64_t o) const { return *at(o, 1); }
    uint32_t u16(uint64_t o) const { const uint8_t* p = at(o, 2); return (uint32_t)(p[0] << 8 | p[1]); }
    uint32_t u32(uint64_t o) const { return u16(o) << 16 | u16(o + 2); }
    uint64_t ref(uint64_t base, uint64_t o) const { return base + u32(o + 4); }  // a reference: its kind, then the way from `base`
    uint64_t entry(uint64_t base, uint64_t table, uint32_t i) const {
        if (i >= u32(table)) throw std::runtime_error("no such entry");
        return ref(base, table + 4 + 8 * (uint64_t)i);
    }
    bool is(uint64_t o, std::string_view text) const { return !std::memcmp(at(o, text.size()), text.data(), text.size()); }
};

struct Archive {
    disc::Partition& disc;
    uint64_t start = 0;
    uint32_t size = 0;

    Part part(uint64_t from, uint32_t of) const {
        if (of > kMostPart || from + of > size) throw std::runtime_error("a part is outside");
        Part p;
        p.bytes.resize(of);
        if (!disc.read(start + from, of, p.bytes.data())) throw std::runtime_error("it cannot be read");
        return p;
    }
};

uint32_t number_of(const Part& names, const char* name) {
    constexpr uint64_t kBase = 8;
    const uint64_t table = kBase + names.u32(kBase);
    const std::string_view wanted(name, std::strlen(name) + 1);
    for (uint32_t i = 0, n = names.u32(table); i < n; i++)
        if (const uint64_t at = kBase + names.u32(table + 4 + 4 * (uint64_t)i); at + wanted.size() <= names.bytes.size() && names.is(at, wanted)) return i;
    throw std::runtime_error("no such sound");
}

std::vector<int16_t> decode(const Part& data, uint64_t coefficients, const Part& wave, uint32_t count) {
    std::vector<int16_t> out;
    out.reserve(count);
    int before = (int16_t)data.u16(coefficients + 36), earlier = (int16_t)data.u16(coefficients + 38);
    for (uint64_t frame = 0; out.size() < count; frame += 8) {
        const uint32_t head = wave.u8(frame);
        const int scale = 1 << (head & 15);
        const int a = (int16_t)data.u16(coefficients + 4 * (head >> 4 & 7)), b = (int16_t)data.u16(coefficients + 4 * (head >> 4 & 7) + 2);
        for (int i = 0; i < 14 && out.size() < count; i++) {
            const uint32_t two = wave.u8(frame + 1 + (uint64_t)i / 2);
            const int four = (int)((i % 2 ? two : two >> 4) & 15), step = four > 7 ? four - 16 : four;
            const int now = std::clamp((step * scale * 2048 + 1024 + a * before + b * earlier) >> 11, -32768, 32767);
            earlier = before, before = now;
            out.push_back((int16_t)now);
        }
    }
    return out;
}

std::vector<uint8_t> wav_file(const std::vector<int16_t>& samples, uint32_t rate) {
    std::vector<uint8_t> f;
    const auto put = [&](uint32_t v, int bytes) { for (int i = 0; i < bytes; i++) f.push_back((uint8_t)(v >> 8 * i)); };
    const auto tag = [&](const char* t) { f.insert(f.end(), t, t + 4); };
    const uint32_t size = (uint32_t)samples.size() * 2;
    tag("RIFF"), put(36 + size, 4), tag("WAVE"), tag("fmt "), put(16, 4), put(1, 2), put(1, 2), put(rate, 4), put(rate * 2, 4), put(2, 2), put(16, 2), tag("data"), put(size, 4);
    for (const int16_t s : samples) put((uint16_t)s, 2);
    return f;
}

std::vector<uint8_t> read(const Archive& all, const char* name) {
    constexpr uint64_t kBase = 8;  // of the references in a block: behind its name and size
    const Part head = all.part(0, 64);
    if (!head.is(0, "RSAR")) throw std::runtime_error("it is no sound archive");
    const Part names = all.part(head.u32(16), head.u32(20)), info = all.part(head.u32(24), head.u32(28));
    const auto list = [&](int i) { return info.ref(kBase, kBase + 8 * (uint64_t)i); };

    // the sound: which file, which wave in it, how loud
    const uint32_t wanted = number_of(names, name);
    const uint64_t sounds = list(0);
    uint64_t sound = 0;
    for (uint32_t i = 0; !sound && i < info.u32(sounds); i++)
        if (const uint64_t s = info.entry(kBase, sounds, i); info.u32(s) == wanted) sound = s;
    if (!sound || info.u8(sound + 22) != kWaveSound) throw std::runtime_error("it is another kind of sound");
    const uint32_t file = info.u32(sound + 4), volume = info.u8(sound + 20), number = info.u32(info.ref(kBase, sound + 24));

    // the file in the first group that has it
    const uint64_t places = info.ref(kBase, info.entry(kBase, list(3), file) + 20), place = info.entry(kBase, places, 0);
    const uint64_t group = info.entry(kBase, list(4), info.u32(place)), item = info.entry(kBase, info.ref(kBase, group + 32), info.u32(place + 4));
    const Part f = all.part((uint64_t)info.u32(group + 16) + info.u32(item + 4), info.u32(item + 8));
    if (!f.is(0, "RWSD")) throw std::runtime_error("it is no file of waves");

    const uint64_t data = (uint64_t)f.u32(16) + kBase, waves = f.u32(24);
    const uint64_t s = f.entry(data, data, number), note = f.entry(data, f.ref(data, s + 16), 0);
    const uint64_t wave = waves + f.u32(waves + 12 + 4 * (uint64_t)f.u32(note));
    if (f.u8(wave) != kAdpcm) throw std::runtime_error("it is stored in another way");
    const uint32_t rate = f.u8(wave + 3) << 16 | f.u16(wave + 4), end = f.u32(wave + 12), first = f.u32(wave + 20);
    const uint64_t channel = wave + f.u32(wave + f.u32(wave + 16));
    // the end is counted in half bytes, with the two of each frame's head
    const uint32_t samples = end / 16 * 14 + std::max(end % 16, 1u) - 1;
    if (!samples || samples > kMostSamples || rate < 4000 || rate > 96000) throw std::runtime_error("its length or rate is wrong");
    const Part sound_data = all.part((uint64_t)info.u32(group + 24) + info.u32(item + 12) + first + f.u32(channel), end / 2 + 1);
    std::vector<int16_t> pcm = decode(f, wave + f.u32(channel + 4), sound_data, samples);
    for (int16_t& v : pcm) v = (int16_t)((float)v * kVolume * (float)std::min(volume, 127u) / 127);
    return wav_file(pcm, rate);
}

}  // namespace

std::vector<uint8_t> wav(disc::Partition& disc, int which) {
    if (which < 0 || which >= kCount) return {};
    Archive all{disc};
    try {
        if (!disc.find(kArchive, all.start, all.size)) return {};
        return read(all, kNames[which]);
    } catch (const std::exception& e) {
        LOG("[menu] %s is not heard: %s", kNames[which], e.what());
        return {};
    }
}

}  // namespace menu_sounds
