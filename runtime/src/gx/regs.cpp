// SPDX-License-Identifier: MPL-2.0
#include "gx/regs.h"

#include <bit>
#include <cstring>

namespace gx {
namespace {

constexpr Group bp_group(unsigned r) {
    using enum Group;
    if (r == bp::kGenMode) return GenMode;
    if (r >= 0x01 && r <= 0x04) return Copy;  // sample positions of the copy filter
    if (r >= bp::kIndirectMatrix && r <= 0x1F) return Indirect;
    if (r == bp::kScissorTopLeft || r == bp::kScissorBottomRight || r == bp::kScissorOffset) return Scissor;
    if (r == bp::kLineAndPointSize) return LineAndPointSize;
    if (r >= bp::kIndirectScale && r <= bp::kIndirectOrder) return Indirect;
    if (r >= bp::kTevOrder && r <= 0x2F) return Tev;
    if (r >= bp::kTexCoordScale && r <= 0x3F) return TexCoordScale;
    if (r == bp::kDepthMode) return Depth;
    if (r == bp::kBlendMode || r == bp::kDestinationAlpha) return Blend;
    if (r == bp::kPixelFormat) return PixelFormat;
    if (r >= bp::kCopyTopLeft && r <= 0x54) return Copy;
    if (r == bp::kPaletteSource || r == bp::kPaletteLoad) return Palette;
    if (r >= bp::kTexture && r <= 0x9B) return Texture0 + (r & 3);
    if (r >= 0xA0 && r <= 0xBB) return Texture4 + (r & 3);
    if (r >= bp::kTevColorIn && r <= 0xDF) return Tev;
    if (r >= bp::kTevColor && r <= 0xE7) return TevColors;
    if (r >= bp::kFogRange && r <= bp::kFogColor) return Fog;
    if (r == bp::kAlphaTest) return AlphaTest;
    if (r == bp::kDepthTextureBias || r == bp::kDepthTexture) return DepthTexture;
    if (r >= bp::kTevSwapAndConstants && r <= 0xFD) return Tev;
    return OtherBp;
}
constexpr auto kBpGroups = [] {
    std::array<Group, 256> t{};
    for (unsigned r = 0; r < 256; ++r) t[r] = bp_group(r);
    return t;
}();

constexpr Group cp_group(unsigned r) {
    using enum Group;
    if (r == cp::kVertexParts0 || r == cp::kVertexParts1) return VertexParts;
    if (r >= cp::kFormatA && r < cp::kArrayBase) return VertexFormat0 + (r & 7);
    if (r >= cp::kArrayBase && r < 0xC0) return Arrays;
    return OtherCp;
}

constexpr Group xf_group(unsigned a) {
    using enum Group;
    if (a < 0x100) return Matrices;
    if (a >= xf::kNormalMatrices && a < 0x460) return NormalMatrices;
    if (a >= xf::kPostMatrices && a < 0x600) return PostMatrices;
    if (a >= xf::kLights && a < 0x680) return Lights;
    if (a >= xf::kColorCount && a <= 0x1011) return Material;
    if (a == xf::kMatrixIndex0 || a == xf::kMatrixIndex1) return MatrixIndex;
    if (a >= xf::kViewport && a <= 0x101F) return Viewport;
    if (a >= xf::kProjection && a <= 0x1026) return Projection;
    if (a == xf::kPostTransform || (a >= xf::kTexGenCount && a < xf::kEnd)) return TexGen;
    return OtherXf;
}

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }

// bytes of one number, by the format's code for it: u8, s8, u16, s16, float
constexpr int kNumber[8] = {1, 1, 2, 2, 4, 0, 0, 0};
// bytes of one colour: 565, 888, 888x, 4444, 6666, 8888
constexpr int kColor[8] = {2, 3, 4, 2, 3, 4, 0, 0};

}  // namespace

uint32_t Registers::change_bp(uint8_t reg, uint32_t value) {
    value &= 0xFFFFFF;
    if (reg == bp::kMask) return bp_mask_ = value;
    value = (bp_[reg] & ~bp_mask_) | (value & bp_mask_);
    bp_mask_ = 0xFFFFFF;
    if (reg >= bp::kTevColor && reg < bp::kFogRange) {
        bp_[reg] = value;
        uint32_t& color = tev_colors_[(value >> 23) * 8 + (reg & 7)];
        if (color != value) {
            color = value;
            changed(Group::TevColors);
        }
    } else if (bp_[reg] != value) {
        bp_[reg] = value;
        changed(kBpGroups[reg]);
    }
    return value;
}

void Registers::write_cp(uint8_t reg, uint32_t value) {
    // the chip looks at the lower digit only where there are several registers of a kind
    const uint8_t kind = reg & 0xF0;
    if (kind >= cp::kMatrixIndex0 && kind <= cp::kVertexParts1) reg = kind;
    else if (kind >= cp::kFormatA && kind <= cp::kFormatC) reg &= 0xF7;
    if (cp_[reg] == value) return;
    cp_[reg] = value;
    const Group g = cp_group(reg);
    changed(g);
    if (g == Group::VertexParts) vertex_sizes_.fill(kUnknown);
    else if (g >= Group::VertexFormat0 && g <= Group::VertexFormat7) vertex_sizes_[reg & 7] = kUnknown;
}

void Registers::write_xf(uint32_t address, const uint32_t* values, uint32_t count) {
    // matrices and lights: all words of a command are in one group
    if (address + count <= 0x680 && xf_group(address) == xf_group(address + count - 1)) {
        if (!std::memcmp(&xf_[address], values, count * sizeof values[0])) return;
        std::memcpy(&xf_[address], values, count * sizeof values[0]);
        return changed(xf_group(address));
    }
    Group last = Group::Count;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t a = address + i;
        if (a >= xf::kEnd) return;
        if (xf_[a] == values[i]) continue;
        xf_[a] = values[i];
        const Group g = xf_group(a);
        if (g != last) changed(last = g);
    }
}

int Registers::find_vertex_size(unsigned format) const {
    const uint32_t parts = cp_[cp::kVertexParts0], coords = cp_[cp::kVertexParts1];
    const uint32_t a = cp_[cp::kFormatA + format], b = cp_[cp::kFormatB + format], c = cp_[cp::kFormatC + format];
    int size = std::popcount(parts & 0x1FF);  // matrix indices, one byte each
    bool good = true;
    // how: 0 absent, 1 in the stream, 2 and 3 as index of 8 or 16 bits
    auto add = [&](uint32_t how, int each, int numbers, int indices) {
        if (how == 1) {
            size += each * numbers;
            good &= each != 0;
        } else if (how) {
            size += int(how - 1) * indices;
        }
    };
    const bool three = bits(a, 9, 1);  // normal, tangent and binormal
    add(bits(parts, 9, 2), kNumber[bits(a, 1, 3)], bits(a, 0, 1) ? 3 : 2, 1);
    add(bits(parts, 11, 2), kNumber[bits(a, 10, 3)], three ? 9 : 3, three && bits(a, 31, 1) ? 3 : 1);
    add(bits(parts, 13, 2), kColor[bits(a, 14, 3)], 1, 1);
    add(bits(parts, 15, 2), kColor[bits(a, 18, 3)], 1, 1);
    // texture coordinates: one bit "two numbers", then three bits for the kind of number
    const uint32_t coord[8] = {bits(a, 21, 4), bits(b, 0, 4), bits(b, 9, 4), bits(b, 18, 4), bits(b, 27, 4), bits(c, 5, 4), bits(c, 14, 4), bits(c, 23, 4)};
    for (unsigned i = 0; i < 8; ++i) add(bits(coords, 2 * i, 2), kNumber[coord[i] >> 1], coord[i] & 1 ? 2 : 1, 1);
    vertex_sizes_[format] = int16_t(good ? size : -1);
    return vertex_sizes_[format];
}

}  // namespace gx
