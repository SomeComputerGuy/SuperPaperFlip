// SPDX-License-Identifier: MPL-2.0
// The console's memory as the graphics chip sees it.
#pragma once
#include <cstdint>

#include "gx/flushed.h"

namespace gx {

struct Memory {
    const uint8_t* mem1 = nullptr;
    uint32_t mem1_size = 0;
    const uint8_t* mem2 = nullptr;
    uint32_t mem2_size = 0;
    const Flushed* flushed = nullptr;  // counts before the memory

    // `size` bytes at a physical or a mapped (0x8.., 0x9.., 0xC.., 0xD..) address; nullptr if they are not all memory
    const uint8_t* at(uint32_t address, uint32_t size) const {
        if (flushed) {
            if (const uint8_t* bytes = flushed->find(address, size)) return bytes;
        }
        address &= 0x3FFFFFFF;
        const uint8_t* base = mem1;
        uint32_t room = mem1_size;
        if (address >= kMem2) {
            address -= kMem2;
            base = mem2;
            room = mem2_size;
        }
        return address <= room && size <= room - address ? base + address : nullptr;
    }

private:
    static constexpr uint32_t kMem2 = 0x10000000;
};

}  // namespace gx
