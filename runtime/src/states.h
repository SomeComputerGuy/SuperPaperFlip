// SPDX-License-Identifier: MPL-2.0
// Save states in slots: files in a folder beside the save files, each with a picture of its moment. The game stops only
// while its memory is packed; the folder may be on a slow drive, so threads of their own read, check and write the files.
#pragma once
#include <cstdint>
#include <string>

#include "ppc.h"

namespace states {

constexpr int kSlots = 5, kAutoSlots = 2;     // 1 to 5, the player's; 6 and 7, saved from time to time
constexpr int kLastSlot = 8;                  // where the last session ended
constexpr int kQuickSlot = 9, kBeforeSlot = 10;  // written by the player's shortcut; the moment before the shortcut loaded
constexpr int kAllSlots = 10;

// Before the game runs. `room`: the address of its name for the room, 0: not known.
void open(const std::string& folder, uint64_t game, uint32_t room);

struct Slot {
    bool used = false, compatible = false;  // compatible: this app and this game can load it
    uint64_t created = 0;                   // seconds since 1970
    std::string place;                      // "1-1", or empty
    std::string picture;                    // a PNG file; it may be missing
    uint64_t saves = 0, order = 0;          // console::StateInfo
};
Slot slot(int slot);
// For a state at another place: "" if this app and this game can load it, else the name of the text that says why not
std::string why_not(const std::string& file);
bool remove(int slot);  // false: it is in use, or its file stays

// ---- any thread; what came of it is the next last_result()
void save(int slot);
void load(int slot, bool keep = true);  // `keep`: of kQuickSlot first saves the moment before into kBeforeSlot, and does not load if that fails
// The last three: not loaded, as the moment before could not be saved first, and why.
enum class Result { None, Saved, Loaded, NoMemory, NotSaved, NotWritten, NotLoaded, UnkeptNoMemory, UnkeptNotSaved, UnkeptNotWritten };
struct Last {
    Result result = Result::None;
    int slot = 0;
    unsigned number = 0;  // counts the results
};
Last last_result();
void set_memory_left(int mb);  // above the device's low-memory line; -1: not known
void set_auto(int minutes);  // of play between two automatic states, 0: none
bool working();              // something is still being written: the app should not end yet

// The last session. With hold_start(true) before the game runs it waits at its first retrace, until hold_start(false) or a
// state is loaded. hold_start(false) also gives up a load() whose file is still read: a drive may never answer.
void hold_start(bool on);
bool reads();  // such a file
bool waits_at_start();
// While it waits there: the newest state that belongs to the player's save files as they are, 0: none
int newest();
// The app is being left. Returns when the state is taken, or after a second; the writing goes on.
void save_on_leave();

// ---- the game's thread, at each retrace (live.cpp)
void played(bool held);  // counts the time for the automatic states
bool wanted();           // carry_out() has something to do
bool holds();            // the game waits at its start
void carry_out(Cpu* c, uint32_t function);  // for console::at_next_function

}  // namespace states
