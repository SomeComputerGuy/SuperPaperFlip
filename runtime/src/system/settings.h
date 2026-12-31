// SPDX-License-Identifier: MPL-2.0
// The console's settings that the game looks at, and the two files of the system menu that hold them.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace console {

enum class Region { Japan, America, Europe, Korea };
// by the fourth letter of the game ID; false: a region this game never came out in
bool region_of(char letter, Region& region);

struct Settings {
    uint8_t language = 1;  // 0 Japanese, 1 English, 2 German, 3 French, 4 Spanish, 5 Italian, 9 Korean
    bool wide = true;
    bool progressive = true;
    uint8_t sound = 1;          // 0 mono, 1 stereo, 2 surround
    uint32_t seconds = 0;       // the date and time at the start, counted from 1 January 2000
    bool own_options = false;   // "+" is the app's own button, and "-" opens the game's menu (natives.h, own_words.h)
    std::string save_folder;    // for all discs; the game's own files go to <save_folder>/<game ID>. "": they are not kept
};
uint8_t default_language(Region region);

std::vector<uint8_t> make_sysconf(const Settings& settings, Region region);  // /shared2/sys/SYSCONF
std::vector<uint8_t> make_setting_txt(Region region);  // /title/00000001/00000002/data/setting.txt

}  // namespace console
