// SPDX-License-Identifier: MPL-2.0
#include "gx/texture_cache.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>

#include "gx/hash.h"

namespace gx {
namespace {

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }

// The palette hash of a name covers the entries from the lowest to the highest one in use.
void used_entries(TextureFormat format, const uint8_t* data, uint32_t size, uint32_t& low, uint32_t& high) {
    low = 0xFFFF;
    high = 0;
    for (uint32_t i = 0; i < size; ++i) {
        uint32_t a = data[i], b = a;
        if (format == TextureFormat::C4) {
            a >>= 4;
            b &= 15;
        } else if (format == TextureFormat::C14X2) {
            // Dolphin looks only at the upper byte of these indices. The names in packs depend on that.
            if (i & 1) continue;
            a = b = (a & 0x3F) << 8;
        }
        low = std::min({low, a, b});
        high = std::max({high, a, b});
    }
}

}  // namespace

std::string TextureName::string() const {
    char p[20] = "", s[96];
    if (has_palette(format)) snprintf(p, sizeof p, "_%016llx", (unsigned long long)palette);
    snprintf(s, sizeof s, "tex1_%ux%u%s_%016llx%s_%u", width, height, mipmaps ? "_m" : "", (unsigned long long)texture, p, unsigned(format));
    return s;
}

bool Palettes::load(const Memory& memory, uint32_t source, uint32_t control) {
    const uint32_t to = bits(control, 0, 10), count = bits(control, 10, 11);
    const uint8_t* from = memory.at(source, count * kPlaceBytes);
    if (!from) return false;
    bool changed = false;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t* place = data_.data() + (to + i) % kPlaces * kPlaceBytes;
        if (!std::memcmp(place, from + i * kPlaceBytes, kPlaceBytes)) continue;
        std::memcpy(place, from + i * kPlaceBytes, kPlaceBytes);
        changed = true;
    }
    version_ += changed;
    return true;
}

const uint8_t* Palettes::read(uint32_t place, uint32_t entries) {
    const uint32_t at = place % kPlaces * kPlaceBytes, size = entries * 2;
    if (at + size <= data_.size()) return data_.data() + at;
    joined_.resize(size);
    const uint32_t first = uint32_t(data_.size()) - at;
    std::memcpy(joined_.data(), data_.data() + at, first);
    std::memcpy(joined_.data() + first, data_.data(), size - first);
    return joined_.data();
}

TextureLevels texture_levels(const Registers& r, unsigned slot, TextureFormat format, uint32_t width, uint32_t height) {
    TextureLevels all{1, 0, 0};
    if (bits(r.texture(slot, 0), 5, 2)) all.count = std::min(uint32_t(std::bit_width(std::max(width, height))), (bits(r.texture(slot, 1), 8, 8) + 15) / 16 + 1);
    for (uint32_t l = 0; l < all.count; ++l) {
        const uint32_t w = std::max(width >> l, 1u), h = std::max(height >> l, 1u);
        all.bytes += texture_level_bytes(format, w, h);
        all.texels += w * h;
    }
    return all;
}

uint32_t PreloadedTextures::load_bytes(uint32_t control) { return bits(control, 0, 15) * kLine * (bits(control, 15, 2) == 3 ? 2 : 1); }

bool PreloadedTextures::load(const Memory& memory, const Registers& r, uint32_t control) {
    const uint32_t size = load_bytes(control);
    if (!size) return true;
    const uint8_t* from = memory.at(bits(r.bp(bp::kPreloadSource), 0, 24) << 5, size);
    if (!from) return false;
    data_.resize(kBytes);
    ++version_;
    // 32-bit texels lie in two places: alpha and red, green and blue
    const uint32_t parts = bits(control, 15, 2) == 3 ? 2 : 1;
    for (uint32_t part = 0; part < parts; ++part) {
        uint32_t to = bits(r.bp(bp::kPreloadSource + 1 + part), 0, 15) * kLine;
        for (uint32_t at = part * kLine; at < size && to < kBytes; at += parts * kLine, to += kLine) std::memcpy(&data_[to], from + at, kLine);
    }
    return true;
}

const uint8_t* PreloadedTextures::read(const Registers& r, unsigned slot, TextureFormat format, uint32_t width, uint32_t height, uint32_t levels, uint32_t size) {
    data_.resize(kBytes);
    joined_.resize(size);
    uint32_t place[2] = {bits(r.texture(slot, 3), 0, 15) * kLine, bits(r.texture(slot, 4), 0, 15) * kLine};
    uint8_t* out = joined_.data();
    for (uint32_t l = 0; l < levels; ++l) {
        const uint32_t bytes = texture_level_bytes(format, std::max(width >> l, 1u), std::max(height >> l, 1u));
        if (format == TextureFormat::RGBA8) {
            if (std::max(place[0], place[1]) + bytes / 2 > kBytes) return nullptr;
            for (uint32_t i = 0; i < bytes; i += kLine) {
                uint32_t& from = place[i / kLine & 1];
                std::memcpy(out + i, &data_[from], kLine);
                from += kLine;
            }
        } else {
            uint32_t& from = place[l & 1];  // every other level lies in the other half
            if (from + bytes > kBytes) return nullptr;
            std::memcpy(out, &data_[from], bytes);
            from += bytes;
        }
        out += bytes;
    }
    return joined_.data();
}

uint32_t TextureCache::take_number() {
    if (free_.empty()) {
        owners_.push_back(1);
        return uint32_t(owners_.size()) - 1;
    }
    const uint32_t n = free_.back();
    free_.pop_back();
    owners_[n] = 1;
    return n;
}

void TextureCache::release(uint32_t number, std::vector<uint32_t>& gone) {
    if (--owners_[number]) return;
    forget_twin(number);
    gone.push_back(number);
    leaving_[frame_ % kReuse].push_back(number);
}

void TextureCache::add_twin(uint32_t number, TextureFormat format, uint32_t width, uint32_t height, uint64_t content) {
    forget_twin(number);
    twins_.push_back({number, format, width, height, content});
}

void TextureCache::forget_twin(uint32_t number) {
    std::erase_if(twins_, [&](const Twin& t) { return t.number == number; });
}

// The sheets of the Korean game's font (Asia2_s.brfna). It unpacks them one by one, so nothing in front of them tells what they are.
constexpr uint64_t kKoreanSheets[] = {
    0x014ECCE3E3AAFCF0, 0x0371A257C95CAF28, 0x096CE5B90DF2CF46, 0x11E4E2B3982A12AD, 0x20D5F317EC646AD8,
    0x27D426B594494C0A, 0x28667EF532E698F3, 0x2D996C4AA2897D81, 0x476319626B01BEDA, 0x4B567FE2F34B07FD,
    0x5F809FCBD29CD5A5, 0x6073F4877D9852E1, 0x63EB8DCEF082F614, 0x643484A93011AAD5, 0x7939B6FDA4397464,
    0x7A262AF9E2DF99B4, 0x8347CBB7562DA2CD, 0x981E43B8F5B65AD4, 0x98CE3CF03A92BF53, 0x9E33DCD6B6862CD1,
    0x9F5343C624B95C5E, 0xAB0ADE1DA95DC93D, 0xB03A1152B3FDA811, 0xB356A944D039237B, 0xBD159FC71364F88C,
    0xC5CC5C4789E150F8, 0xCFFB03C62754E9C4, 0xD60C4E6F7604584F, 0xD947A7D183F627A3, 0xDCF0A1F497DF39AF,
    0xEB03E50A8E697DC5, 0xEB3E04B834E11330, 0xF1566C8775ADE224, 0xF31A6D50C37B32BC, 0xF708D246BA733ADE,
    0xF898A0FA50FB10EC, 0xFE41A9F3FDFDE654,
};
static_assert(std::ranges::is_sorted(kKoreanSheets));

// The game loads its font files (BFN) whole and uses the picture in them, so the head of the file's part is in front of it.
static bool font_sheet(const Memory& memory, uint32_t address, TextureFormat format, uint32_t width, uint32_t height) {
    constexpr uint32_t kHead = 32;
    if (format != TextureFormat::I4 || address < kHead) return false;
    const uint8_t* head = memory.at(address - kHead, kHead);
    return head && !std::memcmp(head, "GLY1", 4) && uint32_t(head[26] << 8 | head[27]) == width && uint32_t(head[28] << 8 | head[29]) == height;
}

uint32_t TextureCache::find(const Registers& r, unsigned slot, std::vector<NewTexture>& fresh, std::vector<uint32_t>& texels, std::vector<uint32_t>& gone, std::string& why) {
    const uint32_t image = r.texture(slot, 2), address = bits(r.texture(slot, 5), 0, 24) << 5;
    const uint32_t width = bits(image, 0, 10) + 1, height = bits(image, 10, 10) + 1, number_of_format = bits(image, 20, 4);
    auto bad = [&](const char* what) {
        char s[160];
        snprintf(s, sizeof s, "texture %u at 0x%08X, %ux%u, format %u: %s", slot, address, width, height, number_of_format, what);
        why = s;
        return kNone;
    };
    if (!texture_format_exists(number_of_format)) return bad("this format does not exist");
    const TextureFormat format = TextureFormat(number_of_format);

    const bool mipmaps = bits(r.texture(slot, 0), 5, 2) != 0;
    const auto [levels, size, count] = texture_levels(r, slot, format, width, height);
    const bool preloaded = gx::preloaded(r, slot);
    const uint8_t* data = preloaded ? preloaded_.read(r, slot, format, width, height, levels, size) : watch_.memory().at(address, size);
    if (!data) return bad(preloaded ? "not in texture memory" : "not in memory");

    const uint8_t* palette = nullptr;
    const uint32_t entries = palette_entries(format), palette_format = bits(r.texture(slot, 6), 10, 2);
    uint64_t k[4] = {uint64_t(address) << 32 | image, uint64_t(levels) << 1 | mipmaps, 0, 0};
    if (preloaded) k[3] = uint64_t(r.texture(slot, 3)) << 32 | r.texture(slot, 4);
    if (entries) {
        if (palette_format > 2) return bad("the format of its palette does not exist");
        palette = palettes_.read(bits(r.texture(slot, 6), 0, 10), entries);
        k[1] |= uint64_t(palette_format) << 32;
        k[2] = hash64(palette, entries * 2);
        stats_.bytes_hashed += entries * 2;
    }

    const auto [i, added] = entries_.try_emplace(hash64(k, sizeof k));
    Entry& e = i->second;
    if (added) {
        e = {};
        if (!preloaded) e.range = watch_.range(address, size);
        e.texels = count;
    }
    e.frame = frame_;
    // the blocks are looked at before the texture is read, so a later change cannot be missed
    const uint64_t change = preloaded ? preloaded_.version() : watch_.changed(e.range);
    if (!added && change <= e.seen) {
        ++stats_.hits;
        return e.number;
    }
    e.seen = preloaded ? change : watch_.now();
    const uint32_t base = texture_level_bytes(format, width, height);
    TextureName name{hash64(data, base), 0, uint16_t(width), uint16_t(height), format, mipmaps};
    uint64_t content = name.texture;
    if (levels > 1) {
        const uint64_t both[2] = {content, hash64(data + base, size - base)};
        content = hash64(both, sizeof both);
    }
    stats_.bytes_hashed += size;
    if (!added && content == e.content) {
        ++stats_.hits;
        ++stats_.looked_again;
        return e.number;
    }
    if (added) {
        ++stats_.added;
        texels_ += count;
    } else {
        ++stats_.changed;
        release(e.number, gone);
    }
    e.content = content;
    if (levels == 1 && !entries) {
        for (const Twin& t : twins_) {
            if (t.content != content || t.format != format || t.width != width || t.height != height) continue;
            ++owners_[t.number];
            return e.number = t.number;
        }
    }
    e.number = take_number();
    if (entries) {
        uint32_t low, high;
        used_entries(format, data, base, low, high);
        name.palette = hash64(palette + 2 * low, 2 * (high + 1 - low));
    }
    const size_t at = texels.size();
    fresh.push_back({e.number, uint32_t(at), uint16_t(width), uint16_t(height), levels, name, !preloaded && levels == 1 && (font_sheet(watch_.memory(), address, format, width, height) || std::ranges::binary_search(kKoreanSheets, name.texture))});
    texels.resize(at + count);
    uint32_t* out = texels.data() + at;
    for (uint32_t l = 0; l < levels; ++l) {
        const uint32_t w = std::max(width >> l, 1u), h = std::max(height >> l, 1u);
        decode_texture(format, w, h, data, palette, PaletteFormat(palette_format), out);
        data += texture_level_bytes(format, w, h);
        out += w * h;
    }
    return e.number;
}

void TextureCache::next_frame(std::vector<uint32_t>& gone) {
    ++frame_;
    std::vector<uint32_t>& back = leaving_[frame_ % kReuse];
    free_.insert(free_.end(), back.begin(), back.end());
    back.clear();
    const bool many = texels_ > kManyTexels;
    if (!many && frame_ % 64) return;
    for (auto i = entries_.begin(); i != entries_.end();) {
        if (frame_ - i->second.frame <= (many ? 2 : kKeepFrames)) {
            ++i;
            continue;
        }
        texels_ -= i->second.texels;
        release(i->second.number, gone);
        i = entries_.erase(i);
    }
}

}  // namespace gx
