// SPDX-License-Identifier: MPL-2.0
// The two maps of a level's page (layouts.inc): the whole level, and the room around the player. Both are drawn from one list
// of rooms, ways and things by the same code, each through a window of its own, so what one says the other says too.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "chapter.h"
#include "live.h"
#include "map.h"
#include "state.h"

namespace hud {

// A room on the level's map, in the measure of the game: all at one scale
struct MapRoom {
    int16_t room;
    int32_t x, y;           // the lower left corner of its paper
    int16_t w, h;           // how large that is
    int16_t across[2], up[2];  // what of the room is on it: x, and y or (seen from above) z. `across` fills `w` and `up` fills `h`
};
struct MapWay {
    int16_t link;           // row of chapters.inc
    const char* letter;     // at both ends, where they do not touch
    uint8_t passage;        // 0: none, 1: side by side, 2: one over the other
    bool shut;              // it can be seen while it is shut
    int16_t ends[2][3];     // where it begins in each room, in that room's own measure
};
struct MapGoal { int16_t from, to, flag, room; };  // where the story goes on in these steps, until the flag is set; room -1: in the other town
struct MapDepth { int16_t mark, z; };
struct MapLevel { int16_t page, room, rooms, way, ways, goal, goals; };  // where its rows begin, and how many they are

class LevelMap {
public:
    // `file`: a file of the disc, asked on the map's own thread. `sign`, `person`: RoomMap's
    LevelMap(std::function<bool(const std::string& path, std::vector<uint8_t>& out)> file, std::function<ImagePtr(art::Sign)> sign, std::function<ImagePtr(const std::string& figure)> person, Words words, std::function<ImagePtr(int item)> item);
    ~LevelMap();
    static bool has(int room);
    static float level_height(int room, float w, float h, float unit, bool large);  // how much of a field of w x h the level's map takes; the room's has the rest
    // The app's thread, once for each picture of the page, before the two below. `unit`: a pixel of the page's design in pixels of the display
    void look(const char* room, const State& s, const std::shared_ptr<const Live>& live, const Tones& tones, float unit, int spoilers, uint32_t signs);
    std::vector<Sprite> level(float w, float h, float seconds);
    std::vector<Sprite> room(float w, float h, float seconds, bool whole);
    // What is seen of a map, in pixels of its field and by any small amount. The view stays where a hand has put it until another level, of the room's map another room, comes
    enum Which { Level, Room };
    void zoom(Which which, float factor, float x, float y);  // what is at this place stays there
    void zoom(Which which, float factor);                    // where nobody points: around the player, or what was chosen
    void move(Which which, float dx, float dy);
    void normal(Which which);
    bool enlarged(Which which) const;
    bool movable(Which which) const;  // there is more of it than is seen
    uint32_t kinds() const;        // a bit for each art::Sign that the room has, shown or not
    void finish();                 // waits for what is being drawn (tools)
    std::string describe() const;  // in words what is seen (tools)
private:
    struct Body;
    std::unique_ptr<Body> body_;
};

}  // namespace hud
