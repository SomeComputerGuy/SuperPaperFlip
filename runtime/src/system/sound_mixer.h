// SPDX-License-Identifier: MPL-2.0
// What the game's program on the sound processor does (its library AX): it takes a list of commands, mixes 3 ms of all
// voices and writes them to memory.
#pragma once
#include <cstdint>

namespace console {

constexpr uint32_t kMixedFrames = 96;  // of a list: 3 ms at 32 kHz

struct MixerState {  // from one list to the next
    uint16_t volume, returned_volume[3];
    uint16_t compressor;
};
void mixer_start(MixerState& s);
// Is it the program that mix() stands for? All discs of the game have it.
bool is_known_mixer(uint32_t address, uint32_t size);
// Of what the player hears, 0 to 100. Any thread.
void set_music_volume(int percent);
void set_effects_volume(int percent);
// `list`: its address, and its size in bytes.
void mix(MixerState& s, uint32_t list, uint32_t size);

}  // namespace console
