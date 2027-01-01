// SPDX-License-Identifier: MPL-2.0
#include "gx/texture_decode.h"

#include <algorithm>
#include <cstring>

namespace gx {
namespace {

constexpr uint32_t be16(const uint8_t* p) { return uint32_t(p[0]) << 8 | p[1]; }
// V: one texel, or four of them
using Four = uint32_t __attribute__((vector_size(16)));
template <class V, class A>
constexpr V rgba(V r, V g, V b, A a) { return r | g << 8 | b << 16 | a << 24; }
template <class V>
constexpr V up3(V v) { return (v & 7) << 5 | (v & 7) << 2 | (v & 7) >> 1; }
template <class V>
constexpr V up4(V v) { return (v & 15) * 17; }
template <class V>
constexpr V up5(V v) { return (v & 31) << 3 | (v & 31) >> 2; }
template <class V>
constexpr V up6(V v) { return (v & 63) << 2 | (v & 63) >> 4; }
// intensity is also the alpha
constexpr uint32_t grey(uint32_t i) { return i * 0x01010101; }
template <class V>
constexpr V grey(V i, V a) { return i * 0x010101 | a << 24; }

template <class V>
constexpr V ia8(V v) { return grey(v & 0xFF, v >> 8); }
template <class V>
constexpr V rgb565(V v) { return rgba(up5(v >> 11), up6(v >> 5), up5(v), 255u); }
template <class V>
constexpr V rgb5a3(V v) {
    const V opaque = 0 - (v >> 15);
    return (opaque & rgba(up5(v >> 10), up5(v >> 5), up5(v), 255u)) | (~opaque & rgba(up4(v >> 8), up4(v >> 4), up4(v), up3(v >> 12)));
}

// Goes through the blocks; one that the edge cuts is decoded aside. `block` writes W x H texels, `pitch` apart.
template <uint32_t W, uint32_t H, uint32_t Bytes, class Block>
void blocks(uint32_t width, uint32_t height, const uint8_t* data, uint32_t* out, Block block) {
    for (uint32_t y = 0; y < height; y += H) {
        for (uint32_t x = 0; x < width; x += W, data += Bytes) {
            uint32_t* const to = out + size_t(y) * width + x;
            if (x + W <= width && y + H <= height) {
                block(data, to, width);
                continue;
            }
            uint32_t whole[W * H];
            block(data, whole, W);
            const uint32_t w = std::min(W, width - x), h = std::min(H, height - y);
            for (uint32_t i = 0; i < h; ++i) std::copy_n(whole + i * W, w, to + size_t(i) * width);
        }
    }
}

template <class Texel>
void bits4(uint32_t width, uint32_t height, const uint8_t* data, uint32_t* out, Texel texel) {
    blocks<8, 8, 32>(width, height, data, out, [&](const uint8_t* p, uint32_t* o, uint32_t pitch) {
        for (int y = 0; y < 8; ++y, o += pitch) {
            for (int x = 0; x < 8; x += 2, ++p) {
                o[x] = texel(*p >> 4);
                o[x + 1] = texel(*p & 15);
            }
        }
    });
}
template <class Texel>
void bits8(uint32_t width, uint32_t height, const uint8_t* data, uint32_t* out, Texel texel) {
    blocks<8, 4, 32>(width, height, data, out, [&](const uint8_t* p, uint32_t* o, uint32_t pitch) {
        for (int y = 0; y < 4; ++y, o += pitch) {
            for (int x = 0; x < 8; ++x) o[x] = texel(*p++);
        }
    });
}
template <class Texel>
void bits16(uint32_t width, uint32_t height, const uint8_t* data, uint32_t* out, Texel texel) {
    blocks<4, 4, 32>(width, height, data, out, [&](const uint8_t* p, uint32_t* o, uint32_t pitch) {
        for (int y = 0; y < 4; ++y, o += pitch, p += 8) {
            uint16_t v __attribute__((vector_size(8)));
            std::memcpy(&v, p, sizeof v);
            const Four row = texel(__builtin_convertvector(v << 8 | v >> 8, Four));
            std::memcpy(o, &row, sizeof row);
        }
    });
}

// Two colours and two between them, or one between them and the same without alpha. The colours in between are at
// 3/8 and 5/8, not at the thirds of BC1, and the one without alpha is not black.
void cmpr_quarter(const uint8_t* p, uint32_t* o, uint32_t pitch) {
    const uint32_t a = be16(p), b = be16(p + 2);
    uint32_t c[4] = {rgb565(a), rgb565(b), 0, 0};
    for (int shift = 0; shift < 24; shift += 8) {
        const uint32_t i = c[0] >> shift & 0xFF, k = c[1] >> shift & 0xFF;
        c[2] |= (a > b ? (5 * i + 3 * k) >> 3 : (i + k) >> 1) << shift;
        c[3] |= (a > b ? (3 * i + 5 * k) >> 3 : (i + k) >> 1) << shift;
    }
    c[2] |= 0xFF000000;
    if (a > b) c[3] |= 0xFF000000;
    for (int y = 0; y < 4; ++y, o += pitch) {
        const uint32_t v = p[4 + y];
        o[0] = c[v >> 6];
        o[1] = c[v >> 4 & 3];
        o[2] = c[v >> 2 & 3];
        o[3] = c[v & 3];
    }
}

template <class Color>
void with_palette(TextureFormat format, uint32_t width, uint32_t height, const uint8_t* data, const uint8_t* palette, uint32_t* out, Color color) {
    if (format == TextureFormat::C14X2) {
        const auto entry = [&](uint32_t i) { return be16(palette + 2 * (i & 0x3FFF)); };
        bits16(width, height, data, out, [&](Four i) { return color(Four{entry(i[0]), entry(i[1]), entry(i[2]), entry(i[3])}); });
        return;
    }
    uint32_t table[256];
    for (uint32_t i = 0, n = palette_entries(format); i < n; ++i) table[i] = color(be16(palette + 2 * i));
    if (format == TextureFormat::C4) bits4(width, height, data, out, [&](uint32_t i) { return table[i]; });
    else bits8(width, height, data, out, [&](uint32_t i) { return table[i]; });
}

}  // namespace

uint32_t texture_level_bytes(TextureFormat format, uint32_t width, uint32_t height) {
    using enum TextureFormat;
    const uint32_t w = format == I4 || format == I8 || format == IA4 || format == C4 || format == C8 || format == CMPR ? 8 : 4;
    const uint32_t h = format == I4 || format == C4 || format == CMPR ? 8 : 4;
    return (width + w - 1) / w * ((height + h - 1) / h) * (format == RGBA8 ? 64 : 32);
}

void decode_texture(TextureFormat format, uint32_t width, uint32_t height, const uint8_t* data, const uint8_t* palette, PaletteFormat palette_format, uint32_t* out) {
    switch (format) {
    case TextureFormat::I4: return bits4(width, height, data, out, [](uint32_t v) { return grey(up4(v)); });
    case TextureFormat::I8: return bits8(width, height, data, out, [](uint32_t v) { return grey(v); });
    case TextureFormat::IA4: return bits8(width, height, data, out, [](uint32_t v) { return grey(up4(v), up4(v >> 4)); });
    case TextureFormat::IA8: return bits16(width, height, data, out, ia8<Four>);
    case TextureFormat::RGB565: return bits16(width, height, data, out, rgb565<Four>);
    case TextureFormat::RGB5A3: return bits16(width, height, data, out, rgb5a3<Four>);
    case TextureFormat::RGBA8:
        // alpha and red of the block first, then green and blue
        return blocks<4, 4, 64>(width, height, data, out, [](const uint8_t* p, uint32_t* o, uint32_t pitch) {
            for (int y = 0; y < 4; ++y, o += pitch) {
                for (int x = 0; x < 4; ++x, p += 2) o[x] = rgba<uint32_t>(p[1], p[32], p[33], p[0]);
            }
        });
    case TextureFormat::CMPR:
        return blocks<8, 8, 32>(width, height, data, out, [](const uint8_t* p, uint32_t* o, uint32_t pitch) {
            cmpr_quarter(p, o, pitch);
            cmpr_quarter(p + 8, o + 4, pitch);
            cmpr_quarter(p + 16, o + size_t(4) * pitch, pitch);
            cmpr_quarter(p + 24, o + size_t(4) * pitch + 4, pitch);
        });
    default: break;
    }
    if (palette_format == PaletteFormat::IA8) with_palette(format, width, height, data, palette, out, [](auto v) { return ia8(v); });
    else if (palette_format == PaletteFormat::RGB565) with_palette(format, width, height, data, palette, out, [](auto v) { return rgb565(v); });
    else with_palette(format, width, height, data, palette, out, [](auto v) { return rgb5a3(v); });
}

}  // namespace gx
