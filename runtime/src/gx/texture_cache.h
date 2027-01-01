// SPDX-License-Identifier: MPL-2.0
// Decoded textures, known by number, and the names that texture packs for the Dolphin emulator use for them.
// For the graphics thread only.
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "gx/memory_watch.h"
#include "gx/regs.h"
#include "gx/texture_decode.h"
#include "gx/word_pool.h"

namespace gx {

struct TextureName {
    uint64_t texture;  // hash of the largest level as it is in memory
    uint64_t palette;  // hash of the entries from the lowest to the highest one that is used
    uint16_t width, height;
    TextureFormat format;
    bool mipmaps;  // the filter uses smaller levels, even if there are none
    // As packs write it, without "_mip1" and the ending of the file: tex1_64x32_m_0123456789abcdef_14
    std::string string() const;
};

// A texture that the frame brings: `levels` levels in Frame::texels, the largest first, each half as large as the
// one before (at least 1), without gaps.
struct NewTexture {
    uint32_t number;
    uint32_t first_texel;
    uint16_t width, height;
    uint32_t levels;
    TextureName name;
    bool letters;  // a sheet of the game's font
};

// The palettes in the chip's texture memory.
class Palettes {
public:
    // Carries out a load. false: the source is not in memory.
    bool load(const Memory& memory, uint32_t source, uint32_t control);
    // `entries` entries from the place in a texture's palette register on; valid until the next call
    const uint8_t* read(uint32_t place, uint32_t entries);
    uint32_t version() const { return version_; }  // moves when a load changes something
    // for a save state; always of the same size
    const std::vector<uint8_t>& data() const { return data_; }
    void set_data(const std::vector<uint8_t>& data) { data_ = data, ++version_; }

private:
    // A place counts 16 entries, 32 bytes. The chip keeps them 16 times as wide, so 1024 places fill 512 KB.
    static constexpr uint32_t kPlaces = 1024, kPlaceBytes = 32;
    std::vector<uint8_t> data_ = std::vector<uint8_t>(kPlaces * kPlaceBytes);
    std::vector<uint8_t> joined_;
    uint32_t version_ = 1;
};

// The part of the texture memory that the game fills itself. Usually the chip brings a texture there when a draw needs
// it, and nothing can be seen of that; but the game may load one ahead and then use its memory for something else.
class PreloadedTextures {
public:
    // Carries out a load. false: the source is not in memory.
    bool load(const Memory& memory, const Registers& r, uint32_t control);
    static uint32_t load_bytes(uint32_t control);
    // The texture of these registers (Registers::texture 3 and 4) as it would be in memory: `size` bytes in `levels`
    // levels; valid until the next call. nullptr: it does not fit in.
    const uint8_t* read(const Registers& r, unsigned slot, TextureFormat format, uint32_t width, uint32_t height, uint32_t levels, uint32_t size);
    uint32_t version() const { return version_; }  // moves with every load
    // for a save state: kBytes, or nothing yet
    static constexpr uint32_t kBytes = 1u << 20;
    const std::vector<uint8_t>& data() const { return data_; }
    void set_data(const std::vector<uint8_t>& data) { data_ = data, ++version_; }

private:
    static constexpr uint32_t kLine = 32;
    std::vector<uint8_t> data_;  // only there once the game loads something
    std::vector<uint8_t> joined_;
    uint32_t version_ = 1;
};

// The levels of the texture in this slot, which follow each other in memory, the largest one first
struct TextureLevels { uint32_t count, bytes, texels; };
TextureLevels texture_levels(const Registers& r, unsigned slot, TextureFormat format, uint32_t width, uint32_t height);

inline bool preloaded(const Registers& r, unsigned slot) { return r.texture(slot, 3) >> 21 & 1; }

class TextureCache {
public:
    explicit TextureCache(MemoryWatch& watch) : watch_(watch) {}

    static constexpr uint32_t kNone = ~0u;
    // The number of the texture that these registers describe (Registers::texture 0 to 6); kNone: there
    // is no such texture, see `why`. One that was not there yet is decoded to `texels` and added to `fresh`.
    // A number means the same texels as long as it is not in `gone`; then it is still right for the draws of this
    // frame and older ones, and comes back for another texture after WordPool::kKeep frames at the earliest.
    uint32_t find(const Registers& r, unsigned slot, std::vector<NewTexture>& fresh, std::vector<uint32_t>& texels, std::vector<uint32_t>& gone, std::string& why);

    void next_frame(std::vector<uint32_t>& gone);  // `gone` of the new frame

    // Numbers for textures that are not decoded here (gx/copies.h). Several can own one; the last to release it
    // puts it into `gone`.
    uint32_t take_number();
    void release(uint32_t number, std::vector<uint32_t>& gone);
    uint32_t owners(uint32_t number) const { return owners_[number]; }
    // The texture `number` is made of bytes with this hash. When the game puts the same bytes somewhere else, in
    // memory or in texture memory, and uses them as a texture, find() answers with this number, which gets one more owner.
    void add_twin(uint32_t number, TextureFormat format, uint32_t width, uint32_t height, uint64_t content);
    void forget_twin(uint32_t number);
    void share(uint32_t number) { ++owners_[number]; }  // one release() more

    bool load_palette(uint32_t source, uint32_t control) { return palettes_.load(watch_.memory(), source, control); }
    bool preload(const Registers& r, uint32_t control) { return preloaded_.load(watch_.memory(), r, control); }
    const Palettes& palettes() const { return palettes_; }
    const PreloadedTextures& preloaded() const { return preloaded_; }
    void load_state(const std::vector<uint8_t>& palettes, const std::vector<uint8_t>& preloaded) { palettes_.set_data(palettes), preloaded_.set_data(preloaded); }
    uint32_t memory_version() const { return palettes_.version() + preloaded_.version(); }  // moves when a load changes something

    struct Stats {
        uint64_t hits = 0;
        uint64_t looked_again = 0;  // of these: memory near them had changed, but not the texture
        uint64_t added = 0, changed = 0;
        uint64_t bytes_hashed = 0;  // for names; without what MemoryWatch hashes
    };
    const Stats& stats() const { return stats_; }
    size_t size() const { return entries_.size(); }

private:
    struct Entry {
        uint64_t seen;     // MemoryWatch::now(), or the version of the preloaded textures
        uint64_t content;  // hash of all levels
        MemoryWatch::Range range;
        uint32_t number;
        uint32_t frame;    // of the last use
        uint32_t texels;
    };
    static constexpr uint32_t kKeepFrames = 300;
    static constexpr uint32_t kManyTexels = 16u << 20;  // from here on only textures of the last frames are kept
    static constexpr uint32_t kReuse = WordPool::kKeep;
    struct Twin {
        uint32_t number;
        TextureFormat format;
        uint32_t width, height;
        uint64_t content;
    };

    MemoryWatch& watch_;
    Palettes palettes_;
    PreloadedTextures preloaded_;
    std::unordered_map<uint64_t, Entry> entries_;  // by hash of address, size, format, levels, palette
    uint64_t texels_ = 0;
    std::vector<Twin> twins_;  // few
    std::vector<uint32_t> owners_;  // by number
    std::vector<uint32_t> free_;
    std::vector<uint32_t> leaving_[kReuse];
    uint32_t frame_ = 1;
    Stats stats_;
};

}  // namespace gx
