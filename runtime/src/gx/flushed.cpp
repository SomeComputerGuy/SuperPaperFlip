// SPDX-License-Identifier: MPL-2.0
#include "gx/flushed.h"

#include <algorithm>
#include <cstring>

namespace gx {
namespace {

constexpr uint32_t physical(uint32_t address) { return address & 0x3FFFFFFF; }

}  // namespace

bool Flushed::may_have(uint32_t address, uint32_t size) const {
    if (pieces_.empty() || !size) return false;
    const uint32_t first = address >> kPageBits, last = (address + size - 1) >> kPageBits;
    if (last - first >= kPages) return true;
    for (uint32_t p = first; p <= last; ++p)
        if (pages_[p % kPages]) return true;
    return false;
}

void Flushed::add(uint32_t address, std::vector<uint8_t> bytes) {
    address = physical(address);
    if (bytes.empty()) return;
    const uint32_t end = address + uint32_t(bytes.size());
    if (may_have(address, uint32_t(bytes.size()))) {
        std::erase_if(pieces_, [&](const Piece& p) { return p.address >= address && p.end() <= end; });
        for (Piece& p : pieces_) {
            const uint32_t from = std::max(p.address, address), to = std::min(p.end(), end);
            if (from < to) std::memcpy(p.bytes.data() + (from - p.address), bytes.data() + (from - address), to - from);
        }
    }
    for (uint32_t p = address >> kPageBits; p <= (end - 1) >> kPageBits; ++p) pages_[p % kPages] = true;
    pieces_.push_back({address, std::move(bytes)});
}

void Flushed::drop(uint32_t address, uint32_t size) {
    address = physical(address);
    if (may_have(address, size)) std::erase_if(pieces_, [&](const Piece& p) { return p.address < address + size && address < p.end(); });
}

void Flushed::clear() {
    if (pieces_.empty()) return;
    pieces_.clear();
    std::fill(pages_.begin(), pages_.end(), false);
}

const uint8_t* Flushed::find(uint32_t address, uint32_t size) const {
    address = physical(address);
    if (!may_have(address, size)) return nullptr;
    for (const Piece& p : pieces_)
        if (p.address <= address && address + size <= p.end()) return p.bytes.data() + (address - p.address);
    return nullptr;
}

void Flushed::lay_over(uint32_t address, uint32_t size, uint8_t* bytes) const {
    address = physical(address);
    for (const Piece& p : pieces_) {
        const uint32_t from = std::max(p.address, address), to = std::min(p.end(), address + size);
        if (from < to) std::memcpy(bytes + (from - address), p.bytes.data() + (from - p.address), to - from);
    }
}

}  // namespace gx
