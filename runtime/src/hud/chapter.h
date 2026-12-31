// SPDX-License-Identifier: MPL-2.0
// The rooms of a part of the story as small maps with the ways between them, where the player is, and what is still in each. After Paint
// Splash's overview (level_plan.cpp). What is known of a room comes from the game's save flags alone.
#pragma once
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../art/signs.h"
#include "map.h"
#include "state.h"

namespace hud {

struct ChapterRoom {
    const char *name, *file;  // the file of its shapes: some rooms share one
    float depth;              // in 2D: where most of its ground is
    int8_t column, row;       // its place on the page
};
struct ChapterLink {
    int16_t a, b;      // from one room to another
    int8_t x, y;       // to that side, 0: it doesn't say
    int16_t from, to;  // shut while the story is there; -1: never
    int16_t flag;      // shut until this GSWF is set; -1: none
};
struct ChapterMark {
    enum Kind : uint8_t { Chest, Item, Card, Key, Save, Heal, Shop, Person, Lock, Star, Pillar, Boss, Joins, Task, Hidden, Treasure } kind;
    int16_t room;
    uint8_t spoiler, count;   // the step from which on it is shown; so many are alike
    int16_t from, to;         // it is there while the story is
    int16_t done, needs;      // GSWF that says that it is done, that has to be set before; -1: none
    int16_t item;             // what it is or holds, 0: not known
};
struct ChapterCard { int16_t room, card; };  // the first room of the part where an enemy has it, or where it lies

int chapter_room(const char* name);                              // its number, or -1
const char* chapter_room_name(int room);
const std::vector<int>& chapter_page(int room);                  // all rooms on the page of this one
std::vector<int> chapter_open(int room, const State& s);         // those of them that the player can have come to
using Counts = std::array<int, art::kFirstHead>;                 // by art::Sign
Counts chapter_counts(int room, const State& s, int spoilers);   // what is still there
std::vector<int> chapter_cards(int room, const State& s);          // the Catch Cards of this part that the player does not know yet, by item
int chapter_fortune(const State& s);                            // which of the fortune teller's texts says what to do now, -1: none
bool chapter_hides(int room, const State& s, int spoilers);      // more than chapter_counts() says

class ChapterMap {
public:
    // `file`: a file of the disc, asked on the map's own thread. `sign`: RoomMap::sign
    ChapterMap(std::function<bool(const std::string& path, std::vector<uint8_t>& out)> file, std::function<ImagePtr(art::Sign)> sign);
    ~ChapterMap();
    // The app's thread, for each picture, as RoomMap::show(). `signs`: a bit for each art::Sign that is shown. Nothing: this room has no such page, or it isn't drawn yet.
    std::vector<Sprite> show(const char* room, const State& s, const Tones& tones, float w, float h, float unit, int spoilers, uint32_t signs);
    void finish();
    std::string describe() const;
private:
    struct Page;
    std::unique_ptr<Page> page_;
};

}  // namespace hud
