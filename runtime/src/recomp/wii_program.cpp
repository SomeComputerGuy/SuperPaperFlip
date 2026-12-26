#include "wii_program.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "../disc/crypto.h"
#include "../guest_map.h"
#include "../sha256.h"

namespace wii {
namespace {

uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
void put16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v; }
void put32(uint8_t* p, uint32_t v) { put16(p, v >> 16), put16(p + 2, v); }

std::string hex(const uint8_t* b, size_t n) {
    std::string s;
    for (size_t i = 0; i < n; i++) s += "0123456789abcdef"[b[i] >> 4], s += "0123456789abcdef"[b[i] & 15];
    return s;
}

bool inside(uint64_t offset, uint64_t size, uint64_t total) { return offset <= total && size <= total - offset; }

constexpr uint32_t kMaxModule = guestmap::kModuleSize;

}  // namespace

bool unpack_lz(const Bytes& in, Bytes& out, std::string& err) {
    err = "the module's packed data is damaged";
    if (in.size() < 8 || in[0] != 0x10) return false;
    size_t size = in[1] | in[2] << 8 | in[3] << 16, at = 4;
    if (!size) size = in[4] | in[5] << 8 | in[6] << 16 | (size_t)in[7] << 24, at = 8;
    if (size > kMaxModule) return false;
    out.clear();
    out.reserve(size);
    while (out.size() < size) {
        if (at >= in.size()) return false;
        const uint8_t flags = in[at++];
        for (int bit = 7; bit >= 0 && out.size() < size; bit--) {
            if (!(flags >> bit & 1)) {
                if (at >= in.size()) return false;
                out.push_back(in[at++]);
                continue;
            }
            if (at + 2 > in.size()) return false;
            const size_t length = (in[at] >> 4) + 3, back = ((in[at] & 15) << 8 | in[at + 1]) + 1;
            at += 2;
            if (back > out.size()) return false;
            for (size_t i = 0; i < length && out.size() < size; i++) out.push_back(out[out.size() - back]);
        }
    }
    err.clear();
    return true;
}

bool link_module(Bytes file, uint32_t base, uint32_t limit, Module& m, std::string& err) {
    err = "the module is damaged";
    m = Module();
    if (file.size() < 0x4C || file.size() > kMaxModule) return false;
    uint8_t sum[20];
    disc::sha1(file.data(), file.size(), sum);
    m.sha1 = hex(sum, 20);
    uint8_t* const f = file.data();
    const uint32_t id = be32(f), count = be32(f + 0x0C), table = be32(f + 0x10), imports = be32(f + 0x28), importSize = be32(f + 0x2C);
    if (!inside(table, 8ull * count, file.size()) || !inside(imports, importSize, file.size())) return false;
    m.base = base;
    m.bss = (base + (uint32_t)file.size() + 31) & ~31u;
    m.bssSize = be32(f + 0x20);
    if (m.bssSize > limit - m.bss || m.bss > limit) return err = "the module is too large", false;
    uint32_t bss = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t at = be32(f + table + 8 * i), size = be32(f + table + 8 * i + 4), offset = at & ~1u;
        if (offset && !inside(offset, size, file.size())) return false;
        if (!offset && size) {
            if (bss || size > m.bssSize) return false;  // one BSS section, as the console's OSLink takes it
            bss = size;
        }
        if ((at & 1) && ((offset | size) & 3)) return false;
        m.sections.push_back({offset, offset ? base + offset : size ? m.bss : 0, size, (at & 1) != 0});
    }
    bool done[2] = {};
    for (uint32_t k = 0; k + 8 <= importSize; k += 8) {
        const uint32_t from = be32(f + imports + k);
        size_t at = be32(f + imports + k + 4);
        if (from && from != id) return err = "the module needs another module", false;
        if (std::exchange(done[from != 0], true)) return false;  // one list each for the main program and itself
        uint32_t place = 0;
        const Module::Section* in = nullptr;
        for (;; at += 8) {
            if (!inside(at, 8, file.size())) return false;
            const uint32_t skip = be16(f + at), type = f[at + 2], section = f[at + 3], add = be32(f + at + 4);
            if (type == 203) break;  // R_DOLPHIN_END
            if (type == 202) {       // R_DOLPHIN_SECTION
                if (section >= m.sections.size() || !m.sections[section].offset) return false;
                in = &m.sections[section];
                place = in->offset;
                continue;
            }
            place += skip;
            if (type == 201 || type == 0) continue;  // R_DOLPHIN_NOP, R_PPC_NONE
            const uint32_t width = type == 4 || type == 6 ? 2 : 4;
            if (!in || place < in->offset || !inside(place - in->offset, width, in->size)) return false;
            if (from && (section >= m.sections.size() || !m.sections[section].addr)) return false;
            const uint32_t to = from ? m.sections[section].addr + add : add;
            m.relocations++;
            if (type == 1) {  // R_PPC_ADDR32
                put32(f + place, to);
            } else if (type == 4) {  // R_PPC_ADDR16_LO
                put16(f + place, to);
            } else if (type == 6) {  // R_PPC_ADDR16_HA
                put16(f + place, (to + 0x8000) >> 16);
            } else if (type == 10) {  // R_PPC_REL24
                const int64_t way = (int64_t)to - (int64_t)(base + place);
                if (way & 3) return false;
                if (way < -0x2000000 || way >= 0x2000000) return err = "a call of the module is out of reach", false;
                put32(f + place, (be32(f + place) & ~0x3FFFFFCu) | ((uint32_t)way & 0x3FFFFFC));
            } else {
                return err = "the module has a relocation of unknown type " + std::to_string(type), false;
            }
            if (type == 1 || type == 4) m.codePointers.push_back(to);
        }
    }
    std::sort(m.codePointers.begin(), m.codePointers.end());
    m.codePointers.erase(std::unique(m.codePointers.begin(), m.codePointers.end()), m.codePointers.end());
    m.image = std::move(file);
    err.clear();
    return true;
}

bool load_program(const Bytes& dol, const Bytes& packedModule, recomp::Program& p, std::string& err) {
    constexpr uint32_t kText = 7, kAll = 18, kEnd = guestmap::kTextBase + guestmap::kMem1Size;
    err = "the main program is damaged";
    if (dol.size() < 0x100) return false;
    for (uint32_t i = 0; i < kAll; i++) {
        const uint32_t offset = be32(&dol[4 * i]), addr = be32(&dol[0x48 + 4 * i]), size = be32(&dol[0x90 + 4 * i]);
        if (!size) continue;
        const bool code = i < kText;
        if (!inside(offset, size, dol.size()) || addr < guestmap::kTextBase || !inside(addr, size, kEnd) || (code && ((addr | size) & 3))) return false;
        p.add({addr, code, Bytes(dol.begin() + offset, dol.begin() + offset + size)});
    }
    const auto overlap = [&] {
        for (size_t i = 1; i < p.sections.size(); i++)
            if (p.sections[i].addr < p.sections[i - 1].end()) return true;
        return false;
    };
    if (overlap()) return false;
    p.entry = be32(&dol[0xE0]);
    if ((p.entry & 3) || !p.area(p.entry)) return false;
    if (const uint32_t size = be32(&dol[0x90 + 4 * (kText + 1)])) {
        // the compiler's exception index, in the second data section: start, size and handler data of each function
        const uint8_t* x = &dol[be32(&dol[4 * (kText + 1)])];
        for (uint32_t i = 0; i + 12 <= size; i += 12) {
            const uint32_t start = be32(x + i), length = be32(x + i + 4);
            const auto* a = p.area(start);
            if (a && !((start | length) & 3) && length && length < 0x20000 && length <= a->hi - start) p.functionIndex[start] = start + length;
        }
    }
    shasum::Sha256 sha;
    sha.update(dol.data(), dol.size());
    if (!packedModule.empty()) {
        Bytes file;
        Module m;
        if (!unpack_lz(packedModule, file, err)) return false;
        sha.update(file.data(), file.size());
        if (!link_module(std::move(file), guestmap::kModuleBase, guestmap::kModuleBase + guestmap::kModuleSize, m, err)) return false;
        for (const Module::Section& s : m.sections)
            if (s.offset && s.size) p.add({s.addr, s.code, Bytes(m.image.begin() + s.offset, m.image.begin() + s.offset + s.size), true});
        if (overlap()) return err = "the module is damaged", false;
        p.codePointers = std::move(m.codePointers);
    }
    uint8_t sum[32];
    sha.final(sum);
    p.sha256 = hex(sum, 32);
    if (p.patch) p.change(*p.patch);
    err.clear();
    return true;
}

}  // namespace wii
