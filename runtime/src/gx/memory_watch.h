// SPDX-License-Identifier: MPL-2.0
// Tells the caches whether the console's memory changed. Many draws share the same arrays of vertices, so the
// memory is watched in blocks: each block is hashed at most once per frame, however many draws use it.
// For the graphics thread only.
#pragma once
#include <cstdint>
#include <vector>

#include "gx/memory.h"

namespace gx {

class MemoryWatch {
public:
    explicit MemoryWatch(const Memory& memory);

    // some blocks that follow each other
    struct Range {
        uint32_t first : 18;
        uint32_t more : 14;  // blocks after the first
    };
    static constexpr uint32_t kLargest = (1u << 24) - 4096;  // bytes that surely fit into one Range

    // The blocks that hold these bytes. They must be memory (Memory::at) and at most kLargest.
    Range range(uint32_t address, uint32_t size) const;

    // The number of the latest change in these blocks. What was read at the time `now()` is still right as long
    // as this is not greater.
    uint64_t changed(Range r) {
        uint64_t latest = 0;
        for (uint32_t b = r.first; b <= uint32_t(r.first) + r.more; ++b) {
            if (blocks_[b].looked != look_) look(b);
            if (blocks_[b].change > latest) latest = blocks_[b].change;
        }
        return latest;
    }
    uint64_t now() const { return clock_; }

    // A new frame, or another moment to look again at every block that is used.
    void next_frame();
    // The game has written there (it cleaned the processor's cache over these bytes).
    void written(uint32_t address, uint32_t size);
    // Changes when the answers of changed() can change.
    uint32_t epoch() const { return epoch_; }

    uint64_t bytes_hashed() const { return bytes_hashed_; }  // since the start
    const Memory& memory() const { return memory_; }

private:
    static constexpr uint32_t kBlockBits = 10;
    static constexpr uint32_t kBlock = 1u << kBlockBits;
    struct Block {
        uint64_t hash = 0;
        uint64_t change = 0;
        uint32_t looked = 0;
    };
    uint32_t block(uint32_t address) const;
    void look(uint32_t block);

    const Memory memory_;
    const uint32_t mem1_blocks_;
    std::vector<Block> blocks_;
    uint64_t clock_ = 0;
    uint32_t look_ = 1;
    uint32_t epoch_ = 0;
    uint64_t bytes_hashed_ = 0;
};

}  // namespace gx
