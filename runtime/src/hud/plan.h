// SPDX-License-Identifier: MPL-2.0
// What every display shows. next() is the only place that decides it; whoever draws, listens or reads asks its answer.
#pragma once
#include <cstdint>

#include "state.h"

namespace hud {

enum class Page : uint8_t {
    None,   // there is no second display for the app: no window, no timer, nothing is read or drawn for one
    Black,
    Title,  // the logo with the cast
    Level   // counters and map
};
enum class Touch : uint8_t { None, Page, Game };  // Page: what only changes the page itself; Game: also what the game does

// What the device and the player's settings say.
struct Device {
    enum Phase : uint8_t { kSetup, kStarting, kPlaying };  // kPlaying from the game's first picture on
    bool second = false;    // there is a second display of the device's own, and it is on
    bool one_chosen = false;  // the player wants one screen
    bool on_tv = false;     // the app itself is on a TV
    bool front = false;     // it is seen
    bool menu = false;      // its own menu is open over the game
    bool level_page = false;  // the setting: off, the title's page stays in play
    bool drawn = true;      // the page that is wanted has all it needs
    bool mapped = true;     // and the map of its room
    Phase phase = kSetup;
};

// The numbers of the level's page. They are those of the picture that the page was last seen with, not of the moment: it fades with them.
struct Figures {
    int32_t chapter = 0, part = 0, hp = 0, most_hp = 0, score = 0, next_score = 0, coins = 0;
};

// What the second display shows now. What it does next also depends on what it shows.
struct Plan {
    Page page = Page::None;
    float black = 1;    // over all of it
    float dim = 0;      // 1: at half its brightness
    Touch touch = Touch::None;
    bool map = false;   // of `room`
    char room[32] = {};
    Figures figures;
    bool window() const { return page != Page::None; }

    // for the next step
    uint32_t loads = 0;
    float own = 1;      // the part of `black` that is not the game's
    float effect = 0;   // for the game's fades that have no number
    float waited = 0;   // seconds, for `drawn` and `mapped`
    bool changing = false;  // it was black since the room began to change
};

// Is the game's memory read? Also while the app is not seen: then the game stands still, and the page comes back as it was.
bool reads(const Device& d);
// `seconds` after `was`. `s` is that of the picture on the first display (shown()); steps 0: there is none yet.
Plan next(const Plan& was, const Device& d, const State& s, float seconds);

}  // namespace hud
