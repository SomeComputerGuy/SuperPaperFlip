// SPDX-License-Identifier: MPL-2.0
// What every display shows. next() is the only place that decides it; whoever draws, listens or reads asks its answer.
#pragma once
#include <cstdint>

#include "state.h"

namespace hud {

enum class Page : uint8_t {
    None,   // there is no second display for the app: no window, no timer, nothing is read or drawn for one
    Black,
    Title,  // the logo with the cast; also while the app's own menu is open
    Level,  // of the running game
    Dark,   // Count Bleck over his void: the game's start and its opening, the scenes at his castle before the player gets there
    Files,  // the logo with the cast over the colours of the save files
    Game    // what the first one shows: a chapter's title and its end, the Mega Star
};
const char* name(Page p);

// What the device and the player's settings say.
struct Device {
    enum Phase : uint8_t { kSetup, kStarting, kPlaying };  // kPlaying from the game's first picture on
    bool second = false;    // there is a second display of the device's own, and it is on
    bool on_tv = false;     // the app itself is on a TV
    bool dark = false;      // the device was put down while the game is on a TV
    bool front = false;     // it is seen
    bool menu = false;      // its own menu, or something else of its own, is open over the game, which stands still
    bool game_there = false;  // the game's picture is on it, below the pages (Plan::wants_game)
    bool level_there = true;  // the level's page had all of it when it was last drawn
    bool level_page = false;  // the setting: off, the title's page is there in play
    bool known = true;  // where the game keeps what the page tells; else the title's page is there in play
    Phase phase = kSetup;
};

// The numbers of the level's page. They are those of the picture that the page was last seen with, not of the moment: it fades with them.
struct Figures {
    int32_t chapter = 0, part = 0, hp = 0, most_hp = 0, score = 0, next_score = 0, coins = 0;
};

enum class Touch : uint8_t { None, Menus, All };  // what of the level's page can be touched: nothing, what opens and closes the menus, all

// What the second display shows now. What it does next also depends on what it shows.
struct Plan {
    Page page = Page::None;
    float black = 1;    // over all of it: how much is gone by `plain` and `fade`
    float plain = 1;    // black that is ours
    Fade fade{};        // the game's, as on the first display
    float dim = 0;      // 1: at half its brightness
    char room[32] = {};  // whose page it is
    Figures figures;
    Touch touch = Touch::None;
    bool wants_game = false;  // the game's picture has to be drawn for it too
    bool window() const { return page != Page::None; }

    // for the next step
    uint32_t loads = 0;
    float own = 1;      // the part of `black` that is not the game's
    float effect = 0;   // for the game's fades that have no number
    bool changing = false;  // it was black since the room began to change
    bool ends = false;      // a chapter does
    float waited = 0;       // for a level's page to be complete
};

// Is the game's memory read? Also while the app is not seen: then the game stands still, and the page comes back as it was.
bool reads(const Device& d);
// `seconds` after `was`. `s` is that of the picture on the first display (shown()); steps 0: there is none yet.
Plan next(const Plan& was, const Device& d, const State& s, float seconds);

}  // namespace hud
