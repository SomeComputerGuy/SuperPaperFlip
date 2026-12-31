// SPDX-License-Identifier: MPL-2.0
// What is in a file of the game (wiimario00 to 03), and whether the game can use it. The game itself compares one sum only: it
// takes an empty file or one of zeros for a game that can be loaded.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace console::save_file {

constexpr size_t kSize = 0x25B8;
constexpr int kFiles = 4;

enum class State { Unused, Used, Damaged };
struct Look {
    State state = State::Damaged;
    int level = 0, coins = 0;
    int minutes = 0;     // played
    std::string room;    // the game's name of it, "he1_01"
    bool sound = false;  // every number in it is one that the game knows; others can end the game or worse
};
bool is_one(const std::string& name);
bool is_earlier(const std::string& folder);  // "before-20261231-101112", also with "-2", then ".R8PE": a save from before a restore (backup.cpp)
Look look(const std::vector<uint8_t>& contents);
std::vector<uint8_t> unused();   // as the game makes them
std::vector<uint8_t> damaged();  // one that the game itself calls damaged

}  // namespace console::save_file
