// Pictures as the graphics chip reads them, in blocks of 4 x 4 texels with 16 bytes each.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace redraw {

enum class Packing : uint32_t { BC7 = 1, ASTC = 2 };  // what computers and NVIDIA's chips read, and what others in phones do

constexpr uint32_t blocks(uint32_t w, uint32_t h) { return (w + 3) / 4 * ((h + 3) / 4); }
// the bytes of `levels` levels, each half as large as the one before (at least 1)
constexpr size_t packed_bytes(uint32_t w, uint32_t h, uint32_t levels) {
    size_t all = 0;
    for (uint32_t l = 0; l < levels; l++) all += size_t(blocks(std::max(w >> l, 1u), std::max(h >> l, 1u))) * 16;
    return all;
}

// Without the blocks that show nothing, which many have in quantity, and back; false: damaged.
std::vector<uint8_t> without_empty(const std::vector<uint8_t>& blocks);
bool with_empty(const std::vector<uint8_t>& stored, Packing packing, std::vector<uint8_t>& blocks);  // `blocks` has the right size

// The texels of one level, red in the lowest byte.
std::vector<uint32_t> unpack(const uint8_t* blocks, uint32_t w, uint32_t h, Packing packing);

// A block without a drawn texel in it or beside it becomes 16 bytes of 0.
void pack(const std::vector<uint32_t>& texels, int w, int h, Packing packing, std::vector<uint8_t>& out);  // appends

}  // namespace redraw
