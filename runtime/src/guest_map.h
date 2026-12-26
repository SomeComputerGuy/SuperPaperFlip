#pragma once
#include <cstdint>

namespace guestmap {

// where recompiled code may lie: calls through pointers look functions up in g_ppc_text_table, one
// entry for each instruction of this range (recomp/emit.cpp): the Wii's MEM1, then two areas the console
// doesn't have, for the game's add-on module (with its BSS behind it) and for code of mods.
constexpr uint32_t kTextBase = 0x80000000;
constexpr uint32_t kTextSize = 0x02000000;
constexpr uint32_t kMem1Size = 0x01800000;
constexpr uint32_t kModuleBase = 0x81800000, kModuleSize = 0x00400000;
constexpr uint32_t kModBase = 0x81C00000, kModSize = 0x00400000;

// the rest of the memory. The range above and MEM2 can also be used at their uncached addresses.
constexpr uint32_t kMem2Base = 0x90000000, kMem2Size = 0x04000000;
constexpr uint32_t kUncached = 0x40000000;  // added to an address; the runtime itself uses only the cached ones, since the
                                            // compiler takes both for different memory (recomp/ops.c, HIDE)
constexpr uint32_t kLockedCache = 0xE0000000, kLockedCacheSize = 0x4000;

}  // namespace guestmap
