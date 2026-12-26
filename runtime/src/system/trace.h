// SPDX-License-Identifier: MPL-2.0
// A record of what happens, for tests: two runs with the same input give the same one.
#pragma once
#include <cstdint>

#include "ppc.h"

namespace console {

using Trace = void (*)(uint64_t time, const char* what, uint32_t a, uint32_t b);
extern Trace g_trace;  // nullptr: none is kept
void trace_event(const Cpu* c, const char* what, uint32_t a, uint32_t b);
inline void trace(const Cpu* c, const char* what, uint32_t a, uint32_t b = 0) {
    if (g_trace) trace_event(c, what, a, b);
}

}  // namespace console
