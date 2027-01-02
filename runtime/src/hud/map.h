// SPDX-License-Identifier: MPL-2.0
// The map of the room on the level's page: the ground, the player, and signs for ways, people, places and things. After Paint Splash's
// level map (level_hud.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../art/signs.h"
#include "live.h"
#include "room_plan.h"

namespace hud {

struct Sprite {
    ImagePtr image;
    float x, y, w, h;   // in pixels of the map's field, from its top left corner
    float alpha = 1;
    int count = 1;      // more than one: so many of them are there, a number says it
    std::string text{}; // instead of an image: these words, with something light behind them
    bool own = false;   // these words are what the place itself is called, not where something leads: with something dark behind them
    uint32_t plate = 0;
    bool disc = false;
    int says = -1, item = 0;
};
// Signs that are wider than high are a little less high, so that all look equally large
inline float even(const Image& i) { return std::min(1.0f, std::sqrt((float)i.h / (float)i.w)); }
using Words = std::function<std::string(const std::string& key)>;  // what to write for a message of the game; the app's thread
inline float wide_of(const std::string& words, float tall) {       // about; only who draws the letters knows better
    float wide = 0.45f;
    for (const char one : words) {
        const auto c = (unsigned char)one;
        if ((c & 0xC0) != 0x80) wide += (c >= 0xE3 && c <= 0xED) || c == 0xEF ? 1 : 0.52f;
    }
    return tall * wide;
}

class RoomMap {
public:
    explicit RoomMap(std::function<art::Signs()> signs, std::function<art::Picture(const std::string& name)> figure = {}, Words words = {});  // asked once, and once for each person, on the map's own thread
    ~RoomMap();
    // The app's thread, for each picture. `room`: whose page it is, empty: none. `unit`: a pixel of the page's design in pixels of the display.
    // `whole`: all of the room is seen at once, not the part around the player. `signs`: a bit for each art::Sign that is shown. `spoilers`: as for the chapter's map. Nothing comes back if there is no map.
    std::vector<Sprite> show(const char* room, const State& s, const std::shared_ptr<const Live>& live, const Tones& tones, float w, float h, float unit, float seconds, bool whole = false, uint32_t signs = ~0u, int spoilers = 0);
    uint32_t kinds() const;  // a bit for each art::Sign that this room has, shown or not
    ImagePtr sign(art::Sign which) const;  // null: it isn't there yet, or not on the disc
    ImagePtr person(const std::string& figure);  // the same of a file in a/
    void take();
    bool none() const;              // the room has no map, and gets none
    void finish();                  // waits for what is being drawn (tools)
    std::string describe() const;   // in words what is seen (tools)
    int drawn() const;              // how many maps were drawn so far (tools)
private:
    struct Page;
    std::unique_ptr<Page> page_;
};

}  // namespace hud
