// SPDX-License-Identifier: MPL-2.0
// The game's threads. Its own library keeps them, their priorities and queues in guest memory; only the choice of the
// next one and the change to it are ours (SelectThread). Each has a host thread with registers and a host stack of its
// own, and exactly one of them runs at any time.
#pragma once
#include <cstdint>

#include "ppc.h"

namespace console {

// Runs the game from `entry` on a new host thread, which becomes the first thread of the game. `prepare` is called there
// before with the registers it starts with.
void start_first_thread(uint32_t entry, void (*prepare)(Cpu* c));

void select_thread(Cpu* c);  // the game's SelectThread(yield)
void give_way(Cpu* c);       // to the more urgent thread that an interrupt handler has made ready (c->preempt)

}  // namespace console
