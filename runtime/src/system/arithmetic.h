// SPDX-License-Identifier: MPL-2.0
// Functions of the game that only calculate, done with the vector instructions of this processor. They leave exactly
// what the game's own leave, in memory and on the clock (Cpu::budget), down to what stays on the stack; what they
// cannot do exactly (a result that is no number, a type of number that is seldom used, an interrupt due in the middle)
// the game's own function does.
#pragma once
#include <span>

#include "ppc.h"

namespace console {

struct Arithmetic {
    const char* name;  // in the program's map
    PpcFunc run;
    PpcFunc* own;
    uint32_t* address = nullptr;  // where the game's own stands, for one that reads its code
};
std::span<const Arithmetic> arithmetic();

}  // namespace console
