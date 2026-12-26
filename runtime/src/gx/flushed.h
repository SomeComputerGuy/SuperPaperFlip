// SPDX-License-Identifier: MPL-2.0
// What the game wrote out of the processor's cache, as it was at that moment. On the console the graphics chip sees
// nothing newer: the game already changes vertices for the next picture while the chip still draws with these bytes.
// Here the memory has the new ones at once, so the bytes are kept until the game knows that the commands are carried out.
// For the graphics thread only.
#pragma once
#include <cstdint>
#include <vector>

namespace gx {

class Flushed {
public:
    void add(uint32_t address, std::vector<uint8_t> bytes);
    void drop(uint32_t address, uint32_t size);  // the memory itself is right there
    void clear();
    // All of these bytes; nullptr: the memory counts.
    const uint8_t* find(uint32_t address, uint32_t size) const;
    // false: surely nothing of them
    bool may_have(uint32_t address, uint32_t size) const;  // a physical address
    // Puts what is known of these bytes over `bytes`.
    void lay_over(uint32_t address, uint32_t size, uint8_t* bytes) const;

private:
    static constexpr uint32_t kPageBits = 10, kPages = 1u << 12;
    struct Piece {
        uint32_t address;
        std::vector<uint8_t> bytes;
        uint32_t end() const { return address + uint32_t(bytes.size()); }
    };
    std::vector<Piece> pieces_;  // where they overlap they have the same bytes
    // a bit for several pages of the memory
    std::vector<bool> pages_ = std::vector<bool>(kPages);
};

}  // namespace gx
