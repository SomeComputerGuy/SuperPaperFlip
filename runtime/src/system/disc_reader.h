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
// The data of the first read that was asked for and not taken. false: the disc cannot be read
bool take(uint64_t at, uint32_t size, uint8_t* to);

}  // namespace console::disc_reader
