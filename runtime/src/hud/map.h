// SPDX-License-Identifier: MPL-2.0
// The map of the room on the level's page: the ground, the player, and signs for ways, people, places and things. After Paint Splash's
// level map (level_hud.cpp).
#pragma once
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
};

class RoomMap {
public:
    explicit RoomMap(std::function<art::Signs()> signs, std::function<art::Picture(const std::string& name)> figure = {});  // asked once, and once for each person, on the map's own thread
    ~RoomMap();
    // The app's thread, for each picture. `room`: whose page it is, empty: none. `unit`: a pixel of the page's design in pixels of the display.
    // `whole`: all of the room is seen at once, not the part around the player. `signs`: a bit for each art::Sign that is shown. Nothing comes back if there is no map.
    std::vector<Sprite> show(const char* room, const State& s, const std::shared_ptr<const Live>& live, const Tones& tones, float w, float h, float unit, float seconds, bool whole = false, uint32_t signs = ~0u);
    uint32_t kinds() const;  // a bit for each art::Sign that this room has, shown or not
    ImagePtr sign(art::Sign which) const;  // null: it isn't there yet, or not on the disc
    void finish();                  // waits for what is being drawn (tools)
    std::string describe() const;   // in words what is seen (tools)
    int drawn() const;              // how many maps were drawn so far (tools)
private:
    struct Page;
    std::unique_ptr<Page> page_;
};

}  // namespace hud
