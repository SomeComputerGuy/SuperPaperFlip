// SPDX-License-Identifier: MPL-2.0
// XXH64 with seed 0, from the xxHash 0.8.2 (BSD) that comes with zstd in third_party. Names of textures are made
// of it, so it must stay this algorithm.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#define XXH_INLINE_ALL
// Read through memcpy: the default way breaks C++'s aliasing rules, and GCC then leaves out writes to small keys.
#define XXH_FORCE_MEMORY_ACCESS 0
#include "../../third_party/zstd/lib/common/xxhash.h"

namespace gx {

// Only for the question whether bytes have changed: three times as fast as XXH64 on small processors. The way of XXH3: each
// piece of 64 bytes is mixed with a key of its own, half of each word times the other half, and what is left is mixed again.
// `size` is a multiple of 64 and at most 1024.
inline uint64_t quick_hash(const uint8_t* data, size_t size) {
    using Pair = uint64_t __attribute__((vector_size(16)));
    static constexpr auto kKeys = [] {
        std::array<uint64_t, 32> k{};
        uint64_t v = 0x9E3779B97F4A7C15;
        for (uint64_t& x : k) {
            v += 0x9E3779B97F4A7C15;
            uint64_t z = (v ^ v >> 30) * 0xBF58476D1CE4E5B9;
            z = (z ^ z >> 27) * 0x94D049BB133111EB;
            x = z ^ z >> 31;
        }
        return k;
    }();
    const auto load = [](const void* from) {
        Pair v;
        std::memcpy(&v, from, sizeof v);
        return v;
    };
    Pair sums[4] = {{kKeys[24], kKeys[25]}, {kKeys[26], kKeys[27]}, {kKeys[28], kKeys[29]}, {kKeys[30], kKeys[31]}};
    for (size_t at = 0, key = 0; at < size; at += 64, ++key) {
        for (size_t i = 0; i < 4; ++i) {
            const Pair d = load(data + at + 16 * i), k = d ^ load(&kKeys[key + 2 * i]);
            sums[i] += (k & 0xFFFFFFFF) * (k >> 32) + __builtin_shufflevector(d, d, 1, 0);
        }
    }
    uint64_t r = size * 0x9E3779B185EBCA87;
    for (size_t i = 0; i < 4; ++i) {
        const unsigned __int128 m = static_cast<unsigned __int128>(sums[i][0] ^ kKeys[2 * i + 8]) * (sums[i][1] ^ kKeys[2 * i + 9]);
        r += uint64_t(m) ^ uint64_t(m >> 64);
    }
    r = (r ^ r >> 37) * 0x165667919E3779F9;
    return r ^ r >> 32;
}

inline uint64_t hash64(const void* data, size_t size) { return XXH64(data, size, 0); }

}  // namespace gx
