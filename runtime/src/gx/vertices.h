// SPDX-License-Identifier: MPL-2.0
// Vertices of the command stream made into vertices for a shader.
//
// A decoded vertex is a row of 32-bit words. Which parts it has says a VertexLayout; they follow each other in
// the order of the bits:
//   Matrices   2 words  rows in the matrix memory, six bits each: position, texture coordinates 0 to 3; 4 to 7
//   Position   3 floats always there; z is 0 if the game gives none
//   Normal     3 floats
//   Tangents   6 floats tangent, binormal
//   Color0, 1  1 word   red in the lowest byte, then green, blue, alpha
//   Coord0..7  2 floats t is 0 if the game gives none
#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <string>
#include <vector>

#include "gx/memory.h"
#include "gx/regs.h"

namespace gx {

namespace part {
constexpr uint16_t kMatrices = 1 << 0, kPosition = 1 << 1, kNormal = 1 << 2, kTangents = 1 << 3, kColor0 = 1 << 4, kColor1 = 1 << 5, kCoord0 = 1 << 6;
}
using VertexLayout = uint16_t;

// words before the parts of these bits, or of the whole vertex
constexpr uint32_t layout_words(VertexLayout l) {
    return (l & part::kMatrices ? 2 : 0) + (l & part::kPosition ? 3 : 0) + (l & part::kNormal ? 3 : 0) + (l & part::kTangents ? 6 : 0) +
           uint32_t(std::popcount(uint32_t(l) >> 4 & 3)) + 2 * uint32_t(std::popcount(uint32_t(l) >> 6));
}
constexpr uint32_t layout_offset(VertexLayout l, uint16_t part) { return layout_words(VertexLayout(l & (part - 1))); }

constexpr int kArrays = 12;  // position, normal, 2 colours, 8 texture coordinates

// How to read the vertices that the registers describe now.
struct VertexReader {
    struct Part {
        uint8_t array;
        uint8_t how;      // 1 in the stream, 2 and 3 as index of 8 or 16 bits
        uint8_t kind;     // of number: u8, s8, u16, s16, float; of colour: 565, 888, 888x, 4444, 6666, 8888
        uint8_t numbers;
        uint8_t shift;    // a number of 1 is this many bits up
        uint8_t in;       // byte in the stream's vertex
        uint8_t out;      // word in the decoded one
        uint8_t skip;     // bytes before the element that an index points to
        uint8_t bytes;    // of an element
    };
    std::array<Part, 14> parts;
    uint8_t part_count = 0;
    uint8_t matrices = 0;       // indices in the stream
    uint16_t matrix_bits = 0;   // which: position, texture coordinates 0 to 7
    VertexLayout layout = 0;
    uint8_t words = 0;          // of a decoded vertex
    uint8_t in_size = 0;
    uint16_t arrays = 0;        // which are used
    std::array<uint32_t, kArrays> base{};
    std::array<uint32_t, kArrays> stride{};
    uint64_t format_key = 0;
    uint64_t key = 0;           // hash of everything that has an effect: parts, formats, used arrays
    const char* error = nullptr;

    void set_format(const Registers& r, unsigned format);
    void set_arrays(const Registers& r);
};

struct ArrayUse {
    uint32_t address;
    uint32_t size;  // 0: not used
};

// Decodes `count` vertices (count * in_size bytes at `in`) to `out`, which has room for all of them. Returns how
// many there are: one whose position has the highest index is left out, as on the chip. -1: an array lies outside
// the memory, see `why`. `used` gets the part of each array that was read.
int decode_vertices(const VertexReader& reader, const Memory& memory, const uint8_t* in, uint32_t count, uint32_t* out,
                    std::array<ArrayUse, kArrays>& used, std::string& why);

}  // namespace gx
