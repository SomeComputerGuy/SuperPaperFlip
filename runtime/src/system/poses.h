// SPDX-License-Identifier: MPL-2.0
// The game's animation of drawn figures, as our own code (poses.cpp); what arithmetic.h says holds here, too.
#pragma once
#include "ppc.h"

namespace console {

void pose(Cpu* c);
extern PpcFunc g_own_pose;
extern uint32_t g_pose_address;

}  // namespace console
