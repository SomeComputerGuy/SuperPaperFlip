// SPDX-License-Identifier: MPL-2.0
// Decoded vertices of display lists, kept from frame to frame. Only vertices: what else is set while a list is
// drawn does not matter here. For the graphics thread only.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "gx/memory_watch.h"
#include "gx/parser.h"
#include "gx/vertices.h"
#include "gx/word_pool.h"

namespace gx {

struct Words {
    uint32_t first;
    uint32_t count;
};

// where vertices are: the middle, and how far they reach from there in each direction
struct Extent {
    float middle[3], reach[3];
};

class VertexCache {
public:
    explicit VertexCache(MemoryWatch& watch) : watch_(watch), table_(1024, kNone) {}

    struct Vertices {
        uint32_t first_word;  // in words()
        int count;            // -1: an array lies outside the memory
        uint32_t use;         // how often this frame has drawn them before
        Extent box;
    };
    // Vertices of a draw in a display list. New ones are added to `fresh`.
    Vertices find(const VertexReader& reader, const Draw& draw, std::vector<Words>& fresh, std::string& why);

    void next_frame();
    const std::vector<uint32_t>& words() const { return pool_.data(); }

    struct Stats {
        uint64_t hits = 0;
        uint64_t looked_again = 0;  // of these: memory near them had changed, but not the vertices
        uint64_t added = 0, changed = 0;
    };
    const Stats& stats() const { return stats_; }
    size_t size() const { return entries_.size(); }

private:
    struct Entry {
        Extent box;
        uint64_t reader_key;
        uint64_t seen;       // MemoryWatch::now() when the vertices were right
        uint32_t address;    // of the draw's first vertex
        uint32_t source;     // vertices in the stream; the kind of primitive does not matter
        uint32_t first_word;
        uint32_t taken;      // words
        uint32_t frame;      // of the last use
        uint32_t uses;       // in that frame
        uint16_t count;
        uint16_t ranges;     // used of `range`
        MemoryWatch::Range range[kArrays + 1];
    };
    static constexpr uint32_t kNone = ~0u;
    static constexpr uint32_t kKeepFrames = 300;
    static constexpr size_t kMany = 50000;  // entries; from here on only those of the last frames are kept
    static size_t mix(uint64_t reader_key, uint32_t address, uint32_t source) {
        const uint64_t h = (reader_key ^ (uint64_t(source) << 32 | address)) * 0x9E3779B97F4A7C15ull;
        return size_t(h ^ h >> 32);
    }
    void put_in_table(uint32_t entry);
    void rebuild_table(size_t size);
    int read(Entry& e, const VertexReader& reader, const Draw& draw, std::string& why);
    void keep(Entry& e, const VertexReader& reader, std::vector<Words>& fresh);
    void remove_old(uint32_t age);

    MemoryWatch& watch_;
    WordPool pool_;
    std::vector<Entry> entries_;
    std::vector<uint32_t> table_;  // open addressing, never more than half full
    std::vector<uint32_t> scratch_;
    std::array<ArrayUse, kArrays> used_{};
    uint32_t last_ = kNone;
    uint32_t frame_ = 1;
    Stats stats_;
};

}  // namespace gx
