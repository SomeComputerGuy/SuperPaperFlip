// SPDX-License-Identifier: MPL-2.0
// A save that a Wii wrote to an SD card (data.bin; Dolphin writes and reads the same). It is encrypted with a key that is in every Wii. That key
// is not part of this program: the player brings it. Layout: https://wiibrew.org/wiki/Savegame_Files
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace console::wii_save {

using Key = std::array<uint8_t, 16>;
// 16 bytes, or 32 letters and digits
bool read_key(const std::vector<uint8_t>& file, Key& key);

struct Save {
    std::string game;  // "R8PE"
    std::map<std::string, std::vector<uint8_t>> files;
};
// Is it such a file, of which game? "": no.
std::string game_of(const std::vector<uint8_t>& file);
// false: it is cut short or damaged. Another key is not noticed here: the files are garbage then, see save_file::look()
bool open(const std::vector<uint8_t>& file, const Key& key, Save& save);

void decrypt(const Key& key, Key iv, uint8_t* data, size_t size);  // AES-128, CBC; whole blocks

}  // namespace console::wii_save
