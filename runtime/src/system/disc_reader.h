// SPDX-License-Identifier: MPL-2.0
// Reads the disc ahead on a host thread: the game gets its data at a fixed time of the console's clock after it asked,
// and only waits for the host when that is slower.
#pragma once
#include <cstdint>

#include "../disc/partition.h"

namespace console::disc_reader {

void start(disc::Partition* disc);  // forgets all reads
void forget();                      // all reads
void ask(uint64_t at, uint32_t size);
// The data of a read that was asked for. false: the disc cannot be read now (lost()); it can be taken after again()
bool take(uint64_t at, uint32_t size, uint8_t* to);

// A read failed several times in a row. Nothing is read until again(), which goes on with that one. Any thread.
bool lost();
extern void (*g_on_lost)();  // when that happens, on the thread that reads
void again();

}  // namespace console::disc_reader
