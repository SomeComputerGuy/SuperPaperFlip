// SPDX-License-Identifier: MPL-2.0
// The game's search for what a ray meets in a room, as our own code (hits.cpp); what arithmetic.h says holds here, too.
#pragma once
#include "ppc.h"

namespace console {

void hit_rays(Cpu* c);
extern PpcFunc g_own_hit_rays;
extern uint32_t g_hit_rays_address;

}  // namespace console
