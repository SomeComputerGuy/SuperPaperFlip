// SPDX-License-Identifier: MPL-2.0
// XXH64 with seed 0, from the xxHash 0.8.2 (BSD) that comes with zstd in third_party. Names of textures are made
// of it, so it must stay this algorithm.
#pragma once
#include <cstddef>
#include <cstdint>

#define XXH_INLINE_ALL
#define XXH_WITH_XXH3
// Read through memcpy: the default way breaks C++'s aliasing rules, and GCC then leaves out writes to small keys.
#define XXH_FORCE_MEMORY_ACCESS 0
#include "../../third_party/zstd/lib/common/xxhash.h"

namespace gx {

// Only for the question whether bytes have changed: on small processors twice as fast as XXH64.
inline uint64_t quick_hash(const void* data, size_t size) { return XXH3_64bits(data, size); }

inline uint64_t hash64(const void* data, size_t size) { return XXH64(data, size, 0); }

}  // namespace gx
