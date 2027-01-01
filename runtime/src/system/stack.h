// SPDX-License-Identifier: MPL-2.0
// For our functions that replace whole functions of the game with calls in them (hits.cpp, poses.cpp): what those leave on the stack and in the registers
#pragma once
#include <bit>
#include <cstdint>

#include "ppc.h"

namespace console {

inline float number(uint32_t at) { return std::bit_cast<float>(ld32(at)); }
inline void store(uint32_t at, double v) { st32(at, std::bit_cast<uint32_t>((float)v)); }
inline void copy(uint32_t to, uint32_t from, uint32_t size) {
    for (uint32_t i = 0; i < size; i += 4) st32(to + i, ld32(from + i));
}
inline uint32_t called_at(uint32_t at) { return at + uint32_t(int32_t(ld32(at) << 6) >> 6 & ~3); }
// as the game's code calls it at `at`
inline void call(Cpu* c, uint32_t function, uint32_t at) {
    c->lr = at + 4;
    c->budget -= PPC_CALL_WORK;
    c->pc = function;
    ppc_dispatch(c);
}

// The registers of floating point from 31 down, kept on the stack and given back: 31 whole at `at`, its two halves as single numbers at `pair`,
// the others 16 bytes below each other. In a large frame the pairs are 4096 bytes lower than meant, under the stack: as far as that instruction reaches.
inline void keep(const Cpu* c, uint32_t at, uint32_t pair, int registers) {
    for (int i = 31; i > 31 - registers; i--, at -= 16, pair -= 16) {
        st64(at, std::bit_cast<uint64_t>(c->f[i].ps0));
        st32(pair, ppc_psq_bits(c->f[i].ps0)), st32(pair + 4, ppc_psq_bits(c->f[i].ps1));
    }
}
inline void give_back(Cpu* c, uint32_t at, uint32_t pair, int registers) {
    for (int i = 31; i > 31 - registers; i--, at -= 16, pair -= 16) c->f[i].ps0 = ldf64(at), c->f[i].ps1 = ldf32(pair + 4);
}
inline void set(Cpu* c, int i, double v) { c->f[i].ps0 = c->f[i].ps1 = v; }

}  // namespace console
