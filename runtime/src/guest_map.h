#pragma once
#include <cstdint>

namespace guestmap {

// where recompiled code may lie: calls through pointers look functions up in g_ppc_text_table, one
// entry for each instruction of this range (recomp/emit.cpp). MEM1 of the Wii, 24 MiB.
constexpr uint32_t kTextBase = 0x80000000;
constexpr uint32_t kTextSize = 0x01800000;

}  // namespace guestmap
