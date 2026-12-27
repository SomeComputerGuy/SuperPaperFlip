// The sounds of the game's own menu for the app's one, read from the player's disc.
#pragma once
#include <cstdint>
#include <vector>

#include "disc/partition.h"

namespace menu_sounds {

enum Which { kCursor, kDecide, kCancel, kTab, kOpen, kClose, kCount };

// It as a WAV file (one channel, 16 bits), as loud as the songs of setup_songs.h; empty: it cannot be read.
std::vector<uint8_t> wav(disc::Partition& disc, int which);

}  // namespace menu_sounds
