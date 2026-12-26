// The console's memory and the table of the game's functions (guest_map.h). Everything else in the 4 GiB
// address space, such as the hardware registers, faults when it is used.
#include <cstdlib>

#include "guest_map.h"
#include "platform.h"
#include "recomp_table.h"
#include "runtime.h"

PpcFunc* g_ppc_text_table = nullptr;

namespace mem {
namespace {
constexpr uint64_t kWindow = 0x100000000;
constexpr size_t kGuard = 0x10000;
}  // namespace

bool init() {
    using namespace guestmap;
    if (!platform::reserve(PPC_MEM_BASE, kWindow)) return false;
    // around the window: an access that runs past either end faults
    for (uint8_t* g : {PPC_MEM_BASE - kGuard, PPC_MEM_BASE + kWindow})
        if (!platform::reserve(g, kGuard)) LOG("[mem] no guard range at %p (taken): an access past the end of the guest's memory isn't caught", g);
    g_ppc_text_table = (PpcFunc*)calloc(kTextSize / 4, sizeof(PpcFunc));  // only the pages in use take memory
    return g_ppc_text_table && platform::map_memory(ptr(kTextBase), ptr(kTextBase + kUncached), kTextSize) &&
           platform::map_memory(ptr(kMem2Base), ptr(kMem2Base + kUncached), kMem2Size) && platform::map_memory(ptr(kLockedCache), nullptr, kLockedCacheSize);
}

void index_functions() {
    for (unsigned i = 0; i < g_recomp_func_count; i++) {
        const uint32_t at = g_recomp_funcs[i].addr - guestmap::kTextBase;
        if (at < guestmap::kTextSize) g_ppc_text_table[at / 4] = g_recomp_funcs[i].fn;
    }
}

bool guest_address(const void* host, uint32_t& ea) {
    const uint64_t at = (uintptr_t)host - (uintptr_t)PPC_MEM_BASE;
    ea = (uint32_t)at;
    return at < kWindow;
}
}  // namespace mem
