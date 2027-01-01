// SPDX-License-Identifier: MPL-2.0
// Copies of the picture memory to textures. The picture of a copy stays on the graphics chip; the game's memory does
// not have its bytes until somebody needs them. This is the list of the copies that are newer than the memory.
// For the graphics thread only, except waiting().
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#include "gx/memory_watch.h"
#include "gx/texture_decode.h"

namespace gx {

struct Copy;
class TextureCache;

// What a copy to a texture reads and makes. The bytes are rows of blocks, as the texture formats have them.
struct CopyShape {
    explicit CopyShape(const Copy& copy);

    enum Kind : uint8_t { R4 = 0, R8Again = 1, RA4 = 2, RA8 = 3, RGB565 = 4, RGB5A3 = 5, RGBA8 = 6, A8 = 7, R8 = 8, G8 = 9, B8 = 10, RG8 = 11, GB8 = 12 };
    int x, y, source_width, source_height;  // the part of the picture memory, inside it
    uint32_t width, height;                 // of the texture
    uint32_t address, stride;               // physical; bytes from one row of blocks to the next
    uint32_t row_bytes = 0, rows = 0;       // of blocks
    Kind kind;
    TextureFormat format;                   // that reads it
    bool half;       // each texel is the mean of 2x2 pixels
    bool depth;      // the depth is copied, its bytes as red, green and blue
    bool alpha;      // the picture memory has it
    bool luminance;  // red, green and blue become brightness and two colour differences first
    bool exists;     // there is something to copy, and a format for it

    uint32_t size() const { return rows ? (rows - 1) * stride + row_bytes : 0; }  // from the first byte to the last
};

class Copies {
public:
    Copies(MemoryWatch& watch, TextureCache& textures) : watch_(watch), textures_(textures) {}

    static constexpr uint32_t kNone = ~0u;
    // Notes a copy. The number of the texture that shows it (TextureCache's numbers); kNone: it goes nowhere.
    // A copy to the same place again keeps the number: its picture changes when the copy is carried out.
    uint32_t add(const Copy& copy, std::vector<uint32_t>& gone);

    // The game has copied the bytes of a whole copy to another place, where only the graphics chip reads them: the same picture
    // is there, too, and memory does not need the bytes. False: it is not such a copy, or memory has its bytes already.
    bool again_at(uint32_t to, uint32_t from, uint32_t size, std::vector<uint32_t>& gone);

    struct Made {
        CopyShape shape;
        uint32_t number;
        uint32_t frame;       // that it was made in
        uint32_t used;        // frame of the last use
        uint64_t memory;      // hash of its rows in memory: when it changes, the game has something newer
        bool written = false;  // its bytes are in memory
        bool look = false;     // the memory may have changed
        bool partial = false;  // a later copy lies above a part of it: its picture alone is not what is there
        bool is(const Made& m) const { return number == m.number && shape.address == m.shape.address; }
    };

    // The number of the copy that is this texture, kNone if none is. Then the texture's bytes count, and copies
    // that needed() finds must be written first.
    uint32_t find(uint32_t address, uint32_t size, TextureFormat format, uint32_t width, uint32_t height, uint32_t levels, std::vector<uint32_t>& gone);
    // Copies with bytes in this range that memory does not have, in the order they were made.
    // Counts as a use of all copies in the range.
    std::vector<Made> needed(uint32_t address, uint32_t size, std::vector<uint32_t>& gone);
    // The bytes of these copies are in memory now.
    void written(const std::vector<Made>& copies);
    // The game may have written there.
    void look_again(uint32_t address, uint32_t size);

    // A new frame. Copies that nobody has used for a long time: they are to be written, then dropped with drop().
    std::vector<Made> next_frame();
    void drop(const std::vector<Made>& copies, std::vector<uint32_t>& gone);

    void drop_all(std::vector<uint32_t>& gone);  // the memory becomes that of a save state

    uint32_t frame() const { return frame_; }
    uint32_t version() const { return version_; }  // changes when the answers of find() can change
    size_t size() const { return made_.size(); }

    // For any thread: does memory lack bytes of a copy in this range? Copies count from the moment the graphics
    // thread has read their command.
    bool waiting(uint32_t address, uint32_t size) const;

private:
    static constexpr uint32_t kKeepFrames = 300;
    uint64_t hash(const CopyShape& s) const;
    uint32_t make_room(const CopyShape& s, std::vector<uint32_t>& gone);  // the number of a copy that the new one repeats
    void drop_changed(uint32_t address, uint32_t size, std::vector<uint32_t>& gone);  // the game's bytes are newer
    void publish();

    MemoryWatch& watch_;
    TextureCache& textures_;
    std::vector<Made> made_;  // in the order they were made; only a few
    uint32_t frame_ = 0, version_ = 0;

    struct Range {
        uint32_t address, size;
    };
    mutable std::mutex mutex_;
    std::vector<Range> waiting_;
    std::atomic<uint32_t> waiting_count_{0};
};

}  // namespace gx
