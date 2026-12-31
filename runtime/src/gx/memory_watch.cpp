// SPDX-License-Identifier: MPL-2.0
#include "gx/memory_watch.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

#include "gx/hash.h"

namespace gx {
namespace {

constexpr uint32_t kMem2 = 0x10000000;

uint32_t blocks_of(uint32_t size, uint32_t bits) { return (size >> bits) + ((size & ((1u << bits) - 1)) != 0); }

}  // namespace

MemoryWatch::MemoryWatch(const Memory& memory)
    : memory_(memory), mem1_blocks_(blocks_of(memory.mem1_size, kBlockBits)), blocks_(size_t(mem1_blocks_) + blocks_of(memory.mem2_size, kBlockBits)) {
    if (blocks_.size() > 1u << 18) throw std::runtime_error("graphics: more memory than can be watched");
}

uint32_t MemoryWatch::block(uint32_t address) const {
    address &= 0x3FFFFFFF;
    return address >= kMem2 ? mem1_blocks_ + ((address - kMem2) >> kBlockBits) : address >> kBlockBits;
}

MemoryWatch::Range MemoryWatch::range(uint32_t address, uint32_t size) const {
    const uint32_t first = block(address), last = size ? block(address + size - 1) : first;
    // an empty range at the end of the memory has no block
    if (first >= blocks_.size()) return {uint32_t(blocks_.size() - 1) & 0x3FFFF, 0};
    return {first & 0x3FFFF, (last - first) & 0x3FFF};
}

void MemoryWatch::look(uint32_t b) {
    Block& k = blocks_[b];
    const bool first = b < mem1_blocks_;
    const uint32_t at = (first ? b : b - mem1_blocks_) << kBlockBits;
    const uint32_t size = std::min(kBlock, (first ? memory_.mem1_size : memory_.mem2_size) - at);
    const uint8_t* bytes = (first ? memory_.mem1 : memory_.mem2) + at;
    uint64_t hash;
    const auto hash_of = [size](const uint8_t* b) { return size % 64 ? hash64(b, size) : quick_hash(b, size); };
    if (uint8_t mixed[kBlock]; memory_.flushed && memory_.flushed->may_have((first ? 0 : kMem2) + at, size)) {
        std::memcpy(mixed, bytes, size);
        memory_.flushed->lay_over((first ? 0 : kMem2) + at, size, mixed);
        hash = hash_of(mixed);
    } else {
        hash = hash_of(bytes);
    }
    bytes_hashed_ += size;
    k.looked = look_;
    if (k.change && k.hash == hash) return;
    k.hash = hash;
    k.change = ++clock_;
}

void MemoryWatch::next_frame() {
    ++epoch_;
    if (++look_) return;
    look_ = 1;  // after two years
    for (Block& b : blocks_) b.looked = 0;
}

void MemoryWatch::written(uint32_t address, uint32_t size) {
    if (!size || !memory_.at(address, size)) return;
    ++epoch_;
    const uint32_t last = block(address + size - 1);
    for (uint32_t b = block(address); b <= last; ++b) blocks_[b].looked = 0;
}

}  // namespace gx
