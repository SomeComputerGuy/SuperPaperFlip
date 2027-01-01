// SPDX-License-Identifier: MPL-2.0
// Four numbers of the game at once, for the functions in arithmetic.cpp, hits.cpp and poses.cpp: the console's single precision exactly
#pragma once
#include <cstdint>
#include <cstring>

#include "ppc.h"

#if defined(__aarch64__)
#include <arm_neon.h>
#define FUSED
#elif defined(__x86_64__)
#include <immintrin.h>
#define FUSED __attribute__((target("fma")))
#endif

namespace console {

typedef float V4 __attribute__((vector_size(16)));
typedef int32_t I4 __attribute__((vector_size(16)));
#define INLINE static inline __attribute__((always_inline))
#define INLINE_MEMBER inline __attribute__((always_inline))

// a function without calls that starts now, with `work` instructions of jumps back before the clock is looked at
inline bool may_run(const Cpu* c, int64_t work) { return !c->preempt && c->budget >= work; }
// pairs are plain numbers in memory
inline bool plain_pairs(const Cpu* c) { return (c->gqr[0] >> 16 & 7) < 4 && (c->gqr[0] & 7) < 4; }

INLINE V4 swapped(V4 v) {
#if defined(__aarch64__)
    return (V4)vrev32q_u8((uint8x16_t)v);
#else
    typedef uint32_t U4 __attribute__((vector_size(16)));
    const U4 b = (U4)v, halves = b << 16 | b >> 16;
    return (V4)((halves & 0x00FF00FF) << 8 | (halves >> 8 & 0x00FF00FF));
#endif
}
INLINE V4 get(uint32_t at) {
    V4 v;
    std::memcpy(&v, ppc_ptr(at), 16);
    return swapped(v);
}
INLINE void put(uint32_t at, V4 v, size_t size = 16) {
    v = swapped(v);
    std::memcpy(ppc_ptr(at), &v, size);
}
// where a result needs no second look: neither a NaN nor so small that the console makes it 0 (ppc_single)
INLINE I4 usual(V4 v) {
    const V4 size = (V4)((I4)v & 0x7FFFFFFF);
    return (I4)(size > (float)PPC_MIN_SINGLE) | (I4)(v == 0);
}
INLINE bool everywhere(I4 yes) {
#if defined(__aarch64__)
    return vminvq_u32((uint32x4_t)yes) != 0;
#else
    return _mm_movemask_ps((__m128)yes) == 15;
#endif
}

// x * y + z, rounded once
#if defined(__aarch64__)
INLINE V4 fused(V4 x, V4 y, V4 z) { return (V4)vfmaq_f32((float32x4_t)z, (float32x4_t)x, (float32x4_t)y); }
inline bool can_fuse() { return true; }
#else
FUSED INLINE V4 fused(V4 x, V4 y, V4 z) { return (V4)_mm_fmadd_ps((__m128)x, (__m128)y, (__m128)z); }
inline bool can_fuse() {
    static const bool can = __builtin_cpu_supports("fma");
    return can;
}
#endif
#define LANES(a, b, i, j, k, l) __builtin_shufflevector(a, b, i, j, k, l)
#define ALL(v, i) LANES(v, v, i, i, i, i)

// The same calculation twice: Quick does it as this processor does and says with ok() whether the console gets the same; if not, Exact.
// Exact leaves the fourth number out.
struct Quick {
    I4 good = {-1, -1, -1, -1};
    V4 seen(V4 v) { return good &= usual(v), v; }
    V4 add(V4 a, V4 b) { return seen(a + b); }
    V4 sub(V4 a, V4 b) { return seen(a - b); }
    V4 mul(V4 a, V4 b) { return seen(a * b); }
    FUSED INLINE_MEMBER V4 mul_add(V4 a, V4 b, V4 c) { return seen(fused(a, b, c)); }
    FUSED INLINE_MEMBER V4 mul_sub(V4 a, V4 b, V4 c) { return seen(fused(a, b, -c)); }
    bool ok() const { return everywhere(good); }
};
struct Exact {
    template <typename Op> static V4 each(V4 a, V4 b, Op op) {
        for (int i = 0; i < 3; i++) a[i] = (float)op(a[i], b[i]);
        return a;
    }
    V4 add(V4 a, V4 b) { return each(a, b, ppc_adds); }
    V4 sub(V4 a, V4 b) { return each(a, b, ppc_subs); }
    V4 mul(V4 a, V4 b) { return each(a, b, ppc_muls); }
    V4 mul_add(V4 a, V4 b, V4 c) { return fuse(a, b, c, 0); }
    V4 mul_sub(V4 a, V4 b, V4 c) { return fuse(a, b, c, 1); }
    static V4 fuse(V4 a, V4 b, V4 c, int sub) {
        for (int i = 0; i < 3; i++) a[i] = (float)ppc_madds(a[i], b[i], c[i], sub, 0);
        return a;
    }
    bool ok() const { return true; }
};

}  // namespace console
