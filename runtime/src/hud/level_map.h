// SPDX-License-Identifier: MPL-2.0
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

struct MapRoom {
    int16_t room;
    int32_t x, y;
    int16_t w, h;
    int16_t across[2], up[2];
};
struct MapWay {
    int16_t link;
    const char* letter;
    uint8_t passage;
    bool shut;
    int16_t ends[2][3];
};
struct MapGoal { int16_t from, to, flag, room; };
struct MapDepth { int16_t mark, z; };
struct MapLevel { int16_t page, room, rooms, way, ways, goal, goals; };

class LevelMap {
public:
    LevelMap(std::function<bool(const std::string& path, std::vector<uint8_t>& out)> file, std::function<ImagePtr(art::Sign)> sign, std::function<ImagePtr(const std::string& figure)> person, Words words, std::function<ImagePtr(int item)> item);
    ~LevelMap();
    static bool has(int room);
    static float level_height(int room, float w, float h, float unit, bool large);
    void look(const char* room, const State& s, const std::shared_ptr<const Live>& live, const Tones& tones, float unit, int spoilers, uint32_t signs);
    std::vector<Sprite> level(float w, float h, float seconds);
    std::vector<Sprite> room(float w, float h, float seconds, bool whole);
    enum Which { Level, Room };
    void zoom(Which which, float factor, float x, float y);
    void zoom(Which which, float factor);
    void move(Which which, float dx, float dy);
    void normal(Which which);
    void mario(Which which);
    bool letter(Which which, int step);
    const std::string& lit() const;
    void unlight();
    ImagePtr door(bool on, bool landing);
    static constexpr uint32_t kLetterPlate = 0x2C62B8, kWayPlate = 0xE8700C;
    bool enlarged(Which which) const;
    bool movable(Which which) const;
    uint32_t kinds() const;
    void finish();
    std::string describe() const;
private:
    struct Body;
    std::unique_ptr<Body> body_;
};

}
