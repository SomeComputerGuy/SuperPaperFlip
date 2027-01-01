// SPDX-License-Identifier: MPL-2.0
// The game's threads. Its own library keeps them, their priorities and queues in guest memory; only the choice of the
// next one and the change to it are ours (SelectThread). Each has a host thread with registers and a host stack of its
// own, and exactly one of them runs at any time.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "ppc.h"

namespace console {

// Runs the game from `entry` on a new host thread, which becomes the first thread of the game. `prepare` is called there
// before with the registers it starts with.
void start_first_thread(uint32_t entry, void (*prepare)(Cpu* c));

void select_thread(Cpu* c);  // the game's SelectThread(yield)
// to the more urgent thread that an interrupt handler has made ready (c->preempt); at the start of `function`, or 0 in a loop
void give_way(Cpu* c, uint32_t function);

// Another thread's functions run here for a while (aside.h): with what it has in the game's memory, and as the only one that is ready.
void stand_in(uint32_t thread, bool on);

// ---- save states. Host stacks cannot be kept: the return addresses on the game's own stacks tell the calls, and every
// thread makes them again, each function going on at its call (ppc_entry).

// `run` is called at the start of every function from now on (not in interrupt handlers); null: no more
void at_next_function(void (*run)(Cpu* c, uint32_t function));
// Within `run`, with its arguments: all threads. False: not possible at this moment, `why` says it.
bool save_threads(Cpu* c, uint32_t function, std::vector<uint8_t>& out, std::string& why);
bool threads_fit(const std::vector<uint8_t>& data);
// Within `run`, when memory and machine are those of the state: the game goes on there. Does not return.
[[noreturn]] void load_threads(const std::vector<uint8_t>& data);
// The running thread is making its calls again after that.
bool calls_again();

}  // namespace console
