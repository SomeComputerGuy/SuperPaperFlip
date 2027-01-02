// SPDX-License-Identifier: MPL-2.0
// The player's changes to the game: "Game changes" and "Cheats" in the settings. Each one runs before single instructions
// of the program, where the game decides, and asks its switch there: it acts at once in the running game, and with
// the switch off the game goes on as it is.
#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "../recomp/program.h"
#include "../recomp/source.h"
#include "natives.h"

namespace mods {

// Before the instruction at `offset` in a function, or at `other` in some versions of the game. It has to be `code` where
// `mask` has bits.
struct Place {
    const char* function;
    uint32_t offset, code, mask;
    PpcFunc run;
    uint32_t other = 0;
    PpcFunc run_other = nullptr;  // there, if it isn't the same
    uint32_t to = 0;
};
extern const std::vector<Place> kPlaces;

// The instructions in this program, sorted. false: its map or its code is not what we know.
bool find_sites(const recomp::Program& program, const console::Map& map, std::vector<recomp::Site>& sites, std::string& err);

// A switch by its name in the settings, from any thread. false: there is no such switch
bool set_option(const std::string& name, int value);

// "give_item" is give_item(). "give" adds these to the game once, in its next step in a room
enum Gift { kCards = 1, kMaps = 2, kStrength = 4, kCharacters = 8, kPixls = 16 };

// The items that the game can give to the player, and how many of each are in the bag. Any thread; empty while no room is open.
struct Item {
    uint32_t number;
    std::string name;
    int held;
};
std::vector<Item> items();
std::string message(std::string_view key);  // of the game's common ones, in its language; empty: there is none, or none yet
std::string item_name(uint32_t number);      // of every one of the game's items, which are also keys, characters, Pixls, maps and cards
int item_icon(uint32_t number);             // its picture's number in wicon.bin; -1: there is none yet
bool give_item(uint32_t number);  // in the game's next step; false: the bag is full, or no room is open

// "switch" is a wish of the player: another character or Pixl, or an item in use, without the quick menu. The game takes it when that
// menu could open, or it ends after a quarter of a second.
enum Switch { kNextCharacter = 1, kNextPixl = 2, kAloud = 0x10000 };  // or the number of one, 65 to 215 or 216 to 231. kAloud: the game's sound for "not possible" says that it ended
// "refused": that sound alone
void state_loaded();  // what the player asked for before is not for this game
void set_seen(float x, float y);  // how much more than the game's own picture is seen, see gx/wide.h
std::string where();  // which room, or on the way to which, and how far the story is, for the log (game thread)
bool switching();  // the quick menu opens for it (game thread)

}  // namespace mods
