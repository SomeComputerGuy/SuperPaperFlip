/* The recompiled game's functions, filled in when its code is loaded (runtime/src/recomp/loader.cpp). */
#pragma once
#include "ppc.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { uint32_t addr; PpcFunc fn; } RecompEntry;

extern const RecompEntry* g_recomp_funcs;
extern unsigned g_recomp_func_count;
extern uint32_t g_recomp_entry_point;

#ifdef __cplusplus
}
#endif
