// SPDX-License-Identifier: MPL-2.0
// The registers of the Wii's graphics chip, as the command stream leaves them.
//
// Three register files: BP (pixels, textures, TEV, copies), CP (vertex formats and arrays) and XF
// (matrices, lights, projection). For each group of registers that belong together a counter says how
// often a value in it changed, so that a user of the state sees what is new without comparing it.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace gx {

namespace bp {
enum : uint8_t {
    kGenMode = 0x00,
    kIndirectMatrix = 0x06,  // three matrices of three registers
    kIndirectMask = 0x0F,
    kIndirectStage = 0x10,  // one for each TEV stage
    kScissorTopLeft = 0x20,
    kScissorBottomRight = 0x21,
    kLineAndPointSize = 0x22,
    kIndirectScale = 0x25,  // 2
    kIndirectOrder = 0x27,
    kTevOrder = 0x28,        // 8, two stages each
    kTexCoordScale = 0x30,   // 8 pairs: s, t
    kDepthMode = 0x40,
    kBlendMode = 0x41,
    kDestinationAlpha = 0x42,
    kPixelFormat = 0x43,
    kDrawDone = 0x45,        // action
    kToken = 0x47,           // action
    kTokenInterrupt = 0x48,  // action
    kCopyTopLeft = 0x49,
    kCopySize = 0x4A,
    kCopyAddress = 0x4B,
    kCopyStride = 0x4D,
    kCopyScale = 0x4E,
    kClearAlphaRed = 0x4F,
    kClearGreenBlue = 0x50,
    kClearDepth = 0x51,
    kCopy = 0x52,        // action
    kCopyFilter = 0x53,  // 2
    kBoxLeftRight = 0x55,  // action: starts a new bounding box
    kBoxTopBottom = 0x56,  // action
    kScissorOffset = 0x59,
    kPreloadSource = 0x60,      // then the places in texture memory: even, odd
    kTexturePreload = 0x63,     // action
    kPaletteSource = 0x64,
    kPaletteLoad = 0x65,        // action
    kTextureInvalidate = 0x66,  // action
    kTexture = 0x80,            // 0x80..0xBB, see texture_slot
    kTevColorIn = 0xC0,         // 16 pairs: colour, alpha
    kTevColor = 0xE0,           // 4 pairs, used twice: see Registers::tev_color
    kFogRange = 0xE8,           // 6
    kFog = 0xEE,                // 4
    kFogColor = 0xF2,
    kAlphaTest = 0xF3,
    kDepthTextureBias = 0xF4,
    kDepthTexture = 0xF5,
    kTevSwapAndConstants = 0xF6,  // 8
    kMask = 0xFE,                 // which bits the next BP write may change
};
// the registers that make the chip do something when written; the others only hold state
constexpr bool is_action(uint8_t r) {
    return r == kDrawDone || r == kToken || r == kTokenInterrupt || r == kCopy || r == kBoxLeftRight || r == kBoxTopBottom ||
           r == kTexturePreload || r == kPaletteLoad || r == kTextureInvalidate;
}
}  // namespace bp

namespace cp {
enum : uint8_t {
    kMatrixIndex0 = 0x30,
    kMatrixIndex1 = 0x40,
    kVertexParts0 = 0x50,  // which parts a vertex has: matrix indices, position, normal, colours
    kVertexParts1 = 0x60,  // texture coordinates
    kFormatA = 0x70,       // 8 formats, three registers each
    kFormatB = 0x80,
    kFormatC = 0x90,
    kArrayBase = 0xA0,  // 16: position, normal, 2 colours, 8 texture coordinates, 4 for indexed XF loads
    kArrayStride = 0xB0,
};
}  // namespace cp

namespace xf {
enum : uint16_t {
    kMatrices = 0x000,         // 64 rows of 4: positions and texture coordinates
    kNormalMatrices = 0x400,   // 32 rows of 3
    kPostMatrices = 0x500,     // 64 rows of 4
    kLights = 0x600,           // 8 of 16 words
    kClipDisable = 0x1005,
    kColorCount = 0x1009,
    kAmbient = 0x100A,         // 2
    kMaterial = 0x100C,        // 2
    kColorControl = 0x100E,    // 2
    kAlphaControl = 0x1010,    // 2
    kPostTransform = 0x1012,
    kMatrixIndex0 = 0x1018,
    kMatrixIndex1 = 0x1019,
    kViewport = 0x101A,        // 6
    kProjection = 0x1020,      // 7
    kTexGenCount = 0x103F,
    kTexGen = 0x1040,          // 8
    kPostTexGen = 0x1050,      // 8
    kEnd = 0x1058,
};
}  // namespace xf

// Registers that change together.
enum class Group : uint8_t {
    // BP
    GenMode,
    Tev,  // inputs, order, swap tables, selected constants
    TevColors,
    AlphaTest,
    DepthTexture,
    Indirect,
    Depth,
    Blend,  // with destination alpha
    PixelFormat,
    Fog,
    Scissor,
    LineAndPointSize,
    TexCoordScale,
    Copy,
    Texture0, Texture1, Texture2, Texture3, Texture4, Texture5, Texture6, Texture7,
    Palette,  // where the next palette comes from
    OtherBp,
    // CP
    VertexParts,
    VertexFormat0, VertexFormat1, VertexFormat2, VertexFormat3, VertexFormat4, VertexFormat5, VertexFormat6, VertexFormat7,
    Arrays,
    OtherCp,
    // XF
    Matrices,
    NormalMatrices,
    PostMatrices,
    Lights,
    Material,  // colours and how they are lit
    MatrixIndex,
    Viewport,
    Projection,
    TexGen,
    OtherXf,
    Count
};
constexpr Group operator+(Group g, unsigned n) { return Group(unsigned(g) + n); }

class Registers {
public:
    // The bits of `value` that count are 24. Returns the value the register has now.
    uint32_t write_bp(uint8_t reg, uint32_t value) {
        // most writes repeat what is there; the colours of TEV share their registers and are looked at one by one
        if (bp_[reg] == value && bp_mask_ == 0xFFFFFF && reg != bp::kMask && (reg < bp::kTevColor || reg >= bp::kFogRange)) return value;
        return change_bp(reg, value);
    }
    void write_cp(uint8_t reg, uint32_t value);
    // Words outside the register file have no effect, as on the chip.
    void write_xf(uint32_t address, const uint32_t* values, uint32_t count);

    uint32_t bp(unsigned reg) const { return bp_[reg & 0xFF]; }
    uint32_t cp(unsigned reg) const { return cp_[reg & 0xFF]; }
    uint32_t xf(unsigned address) const { return address < xf::kEnd ? xf_[address] : 0; }
    // in one piece, for tables of matrices and lights; `address` below xf::kEnd
    const uint32_t* xf_words(unsigned address) const { return &xf_[address]; }

    // BP registers 0xE0..0xE7 stand for two sets of colours; bit 23 of a value says which is meant.
    uint32_t tev_color(unsigned i) const { return tev_colors_[i & 7]; }
    uint32_t tev_constant(unsigned i) const { return tev_colors_[8 + (i & 7)]; }

    // One of the registers of a texture, in the order of texture 0's: 0 filter, 1 levels, 2 size and format,
    // 3 to 5 place in texture memory (even, odd) and address, 6 palette.
    uint32_t texture(unsigned slot, unsigned what) const { return bp_[bp::kTexture + (slot & 4) * 8 + (slot & 3) + what * 4]; }

    // The registers of a save state. All of them count as changed.
    void load(const Registers& saved) {
        const auto before = revisions_;
        *this = saved;
        for (size_t i = 0; i < revisions_.size(); ++i) revisions_[i] = before[i] + 1;
    }

    // How often values in the group have changed. Writing the value that is there already is no change.
    uint32_t revision(Group g) const { return revisions_[size_t(g)]; }

    // Bytes of one vertex of format 0..7 in the stream; -1 if the format names a kind of number that does not exist.
    int vertex_size(unsigned format) const {
        const int16_t size = vertex_sizes_[format & 7];
        return size != kUnknown ? size : find_vertex_size(format & 7);
    }

private:
    static constexpr int16_t kUnknown = -2;
    uint32_t change_bp(uint8_t reg, uint32_t value);
    int find_vertex_size(unsigned format) const;
    void changed(Group g) { ++revisions_[size_t(g)]; }

    std::array<uint32_t, 256> bp_{};
    std::array<uint32_t, 16> tev_colors_{};
    std::array<uint32_t, 256> cp_{};
    std::array<uint32_t, xf::kEnd> xf_{};
    uint32_t bp_mask_ = 0xFFFFFF;
    std::array<uint32_t, size_t(Group::Count)> revisions_{};
    mutable std::array<int16_t, 8> vertex_sizes_{kUnknown, kUnknown, kUnknown, kUnknown, kUnknown, kUnknown, kUnknown, kUnknown};
};

}  // namespace gx
