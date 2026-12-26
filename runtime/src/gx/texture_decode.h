// SPDX-License-Identifier: MPL-2.0
// Textures of the graphics chip made into RGBA8: red in the lowest byte of each word, rows from the top.
#pragma once
#include <cstdint>

namespace gx {

enum class TextureFormat : uint8_t { I4 = 0, I8 = 1, IA4 = 2, IA8 = 3, RGB565 = 4, RGB5A3 = 5, RGBA8 = 6, C4 = 8, C8 = 9, C14X2 = 10, CMPR = 14 };
enum class PaletteFormat : uint8_t { IA8 = 0, RGB565 = 1, RGB5A3 = 2 };

constexpr bool texture_format_exists(uint32_t f) { return f <= 6 || (f >= 8 && f <= 10) || f == 14; }
constexpr bool has_palette(TextureFormat f) { return f == TextureFormat::C4 || f == TextureFormat::C8 || f == TextureFormat::C14X2; }
// entries that the format can name
constexpr uint32_t palette_entries(TextureFormat f) { return f == TextureFormat::C4 ? 16 : f == TextureFormat::C8 ? 256 : f == TextureFormat::C14X2 ? 16384 : 0; }

// Bytes of one level: textures consist of whole blocks of 4x4 to 8x8 texels.
uint32_t texture_level_bytes(TextureFormat format, uint32_t width, uint32_t height);

// Decodes one level: reads texture_level_bytes() at `data`, writes width * height words. `palette` has
// palette_entries() entries of 16 bits, big endian.
void decode_texture(TextureFormat format, uint32_t width, uint32_t height, const uint8_t* data, const uint8_t* palette, PaletteFormat palette_format, uint32_t* out);

}  // namespace gx
