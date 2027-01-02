// SPDX-License-Identifier: MPL-2.0
// The memory of the running game. What a pointer that leads nowhere has is 0.
#pragma once
#include <cstdint>
#include <cstring>

#include "../guest_map.h"
#include "../runtime.h"

namespace hud {

inline bool there(uint32_t at, uint32_t size) {
    const auto in = [&](uint32_t base, uint32_t length) { return at >= base && size <= length && at - base <= length - size; };
    return !(at & 3) && (in(guestmap::kTextBase, guestmap::kTextSize) || in(guestmap::kMem2Base, guestmap::kMem2Size));
}
struct Part {  // of the memory, `size` bytes that are all there, or none
    uint32_t at;
    Part(uint32_t from, uint32_t size) : at(there(from, size) ? from : 0) {}
    explicit operator bool() const { return at; }
    int32_t word(uint32_t o) const { return at ? (int32_t)ld32(at + o) : 0; }
    uint16_t half(uint32_t o) const { return at ? ld16(at + o) : 0; }
    int8_t byte(uint32_t o) const { return at ? (int8_t)ld8(at + o) : 0; }
    float number(uint32_t o) const { return at ? (float)ldf32(at + o) : 0; }
};
inline Part behind(uint32_t pointer, uint32_t size) { return Part(ld32(pointer), size); }

template <size_t N>
void text(char (&to)[N], uint32_t from) {
    memset(to, 0, N);
    if (there(from & ~3u, N + 4)) strncpy(to, (const char*)ppc_ptr(from), N - 1);
}

}  // namespace hud
