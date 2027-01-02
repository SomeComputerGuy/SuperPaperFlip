#include "packed.h"

#include <basisu_transcoder.h>
#include <basisu_transcoder_internal.h>
#include <basisu_astc_helpers.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>

namespace redraw {
namespace {

using Block = std::array<uint8_t, 16>;

Block packed(const basist::color_rgba (&texels)[16], Packing packing) {
    static std::once_flag once;
    std::call_once(once, basist::basisu_transcoder_init);
    Block b{};
    if (packing == Packing::BC7) basist::bc7f::fast_pack_bc7_auto_rgba(b.data(), texels, basist::bc7f::cPackBC7FlagDefault);
    else basist::bc7f::fast_pack_astc(b.data(), texels);
    return b;
}

}  // namespace

std::vector<uint8_t> without_empty(const std::vector<uint8_t>& blocks) {
    const size_t count = blocks.size() / 16;
    std::vector<uint8_t> out((count + 7) / 8);  // a bit for each: it is there
    for (size_t n = 0; n < count; n++) {
        const auto b = blocks.begin() + ptrdiff_t(n * 16);
        if (std::all_of(b, b + 16, [](uint8_t v) { return !v; })) continue;
        out[n / 8] |= uint8_t(1 << n % 8);
        out.insert(out.end(), b, b + 16);
    }
    return out;
}

bool with_empty(const std::vector<uint8_t>& stored, Packing packing, std::vector<uint8_t>& blocks) {
    basist::color_rgba none[16];
    std::memset(none, 0, sizeof none);
    const Block nothing = packed(none, packing);
    const size_t count = blocks.size() / 16;
    size_t at = (count + 7) / 8;
    if (stored.size() < at) return false;
    for (size_t n = 0; n < count; n++) {
        const bool there = stored[n / 8] >> n % 8 & 1;
        if (there && stored.size() - at < 16) return false;
        if (there && std::all_of(&stored[at], &stored[at] + 16, [](uint8_t v) { return !v; })) return false;
        if (there) std::memcpy(&blocks[n * 16], &stored[at], 16), at += 16;
        else std::memcpy(&blocks[n * 16], nothing.data(), 16);
    }
    return at == stored.size();
}

std::vector<uint32_t> unpack(const uint8_t* from, uint32_t w, uint32_t h, Packing packing) {
    std::vector<uint32_t> out(size_t(w) * h);
    for (uint32_t y = 0; y < h; y += 4)
        for (uint32_t x = 0; x < w; x += 4, from += 16) {
            uint32_t block[16]{};
            if (packing == Packing::BC7) basist::bc7u::unpack_bc7(from, reinterpret_cast<basist::color_rgba*>(block));
            else if (astc_helpers::log_astc_block one; astc_helpers::unpack_block(from, one, 4, 4)) astc_helpers::decode_block(one, block, 4, 4, astc_helpers::cDecodeModeLDR8);
            for (uint32_t i = 0; i < 16; i++)
                if (x + i % 4 < w && y + i / 4 < h) out[size_t(y + i / 4) * w + x + i % 4] = block[i];
        }
    return out;
}

void pack(const std::vector<uint32_t>& texels, int w, int h, Packing packing, std::vector<uint8_t>& out) {
    const size_t from = out.size();
    out.resize(from + size_t(blocks(uint32_t(w), uint32_t(h))) * 16);
    uint8_t* to = &out[from];
    auto at = [&](int x, int y) -> const uint32_t& { return texels[size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; };
    for (int y = 0; y < h; y += 4)
        for (int x = 0; x < w; x += 4, to += 16) {
            bool drawn = false;  // also on the other side, which is next to it where the picture repeats
            for (int i = 0; i < 36 && !drawn; i++) drawn = texels[size_t((y - 1 + i / 6 + h) % h) * w + (x - 1 + i % 6 + w) % w] >> 24;
            if (!drawn) continue;
            basist::color_rgba block[16];
            for (int i = 0; i < 16; i++) std::memcpy(&block[i], &at(x + i % 4, y + i / 4), 4);
            std::memcpy(to, packed(block, packing).data(), 16);
        }
}

}  // namespace redraw
