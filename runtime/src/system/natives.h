// SPDX-License-Identifier: MPL-2.0
// The game's functions that ours take the place of, and the addresses of what we use of the program. They are found by
// name in the program's map, a text file with a line for each: name, "func" or "data", address (hexadecimal).
#pragma once
#include <map>
#include <string>
#include <vector>

#include "../recomp/program.h"
#include "../recomp/source.h"
#include "../recomp/wii_program.h"
#include "machine.h"

namespace console {

using Map = std::map<std::string, uint32_t>;
bool read_map(const std::string& text, Map& map, std::string& err);

// The map of the program with this hash (recomp::Program::sha256), from system/maps. false: an unknown one
bool map_of(const std::string& program, Map& map);
std::vector<Map> all_maps();
// Whether what changes() writes over, and the functions that ours take the place of, are where this map says.
bool fits(const recomp::Program& program, const Map& map);

bool find_addresses(const Map& map, Addresses& addresses, std::string& err);
std::vector<recomp::Native> find_natives(const Map& map);
extern uint32_t g_map_work;  // where the game keeps the address of its rooms (find_natives)

// What we change in the program itself: the title screen fills the picture.
recomp::CodePatch changes(const Map& map, bool own_options);  // Settings::own_options

// The add-on module, linked for its place. The game loads it as well and wants to link it on its heap (OSLink).
void set_module(wii::Module module);

}  // namespace console
