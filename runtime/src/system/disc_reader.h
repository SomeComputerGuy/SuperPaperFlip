// SPDX-License-Identifier: MPL-2.0
// Reads the disc ahead on a host thread: the game gets its data at a fixed time of the console's clock after it asked,
// and only waits for the host when that is slower, no longer than g_until.
#pragma once
#include <chrono>
#include <cstdint>

#include "../disc/partition.h"

namespace console::disc_reader {

void start(disc::Partition* disc);  // forgets all reads
void forget();                      // all reads
void ask(uint64_t at, uint32_t size);
// The data of a read that was asked for. false: it is not there yet, or the disc cannot be read now (lost()); it can be taken later
bool take(uint64_t at, uint32_t size, uint8_t* to);

// how long take() may wait; without it, until the data is there
extern std::chrono::steady_clock::time_point (*g_until)();

// A read failed several times in a row, or takes longer than g_longest after it was first to be taken. Nothing is read until again(), which goes on with that one. Any thread.
bool lost();
bool can_read(disc::Partition& fresh);  // what could not be read, from the disc opened anew
extern std::chrono::milliseconds g_longest;
extern void (*g_on_lost)();  // when that happens, on the thread that reads or takes
void again();

}  // namespace console::disc_reader
