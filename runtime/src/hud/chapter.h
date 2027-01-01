// SPDX-License-Identifier: MPL-2.0
// The rooms of a part of the story as small maps with the ways between them, where the player is, and what is still in each. After Paint
// Splash's overview (level_plan.cpp). What is known of a room comes from the game's save flags alone.
#pragma once
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../art/signs.h"
#include "map.h"
#include "state.h"

namespace hud {

struct ChapterRoom {  // a room, or a part of one that has its own place on the page
    enum : uint8_t { Start = 1, Above = 2, Turned = 4 };  // where one comes in; seen from above; seen from behind, so that x gets smaller to the right
    const char *name, *file;  // the file of its shapes: some rooms share one
    float depth;              // in 2D: where most of its ground is
    int8_t page;              // the rooms that are shown together; -1: none
    uint8_t what;
    float x, y, w, h;         // its place on the page from the lower left, in a measure of the page's own
    int16_t low[3], high[3];  // what of the room it is, in the game's measure
    const char* number;       // what stands at the room and at each door to it, so that one finds the other: a number, a letter or nothing
    const char* title;        // the message with its name, a row of kRoomNames, or nothing: many have no name in the game
};
// Names that the game only says within a sentence: in which message of the disc, from which letter on and how many, without what stands in <>
struct ChapterRoomName {
    enum Language { English, French, German, Italian, Spanish, Japanese, Korean, kLanguages };
    const char* room;
    struct { const char* message; int16_t at, length; uint32_t sum; } in[kLanguages];  // no message: it has none in this language. `sum`: FNV-1a of the name
};
struct ChapterLink {
    enum Kind : uint8_t { Door, Pipe, Lift, Steps, Hole, Path, Warp } kind;
    enum : uint8_t { OneWay = 1, Secret = 2, Line = 4, Near = 8, Plain = 16 };  // Plain: who is in the second room sees the hidden way. Line: it is drawn from room to room; else only the number at the door says where it leads. Near: both ends lie so close together that only the room's map has them
    int16_t a, b;      // from one room to another, or to another door of the same; b -1: to another page
    uint8_t what;
    float ax, ay, bx, by;  // the foot of the door in each of the rooms
    float from_x, from_y, to_x, to_y;  // the line: from edge to edge
    int8_t bend;       // 0: straight. 1: across, up or down at x `at`, across. 2: up or down, across at y `at`, up or down
    float at;
    int16_t from, to;  // shut while the story is there; -1: never
    int16_t flag;      // shut until this GSWF is set; -1: none
    int16_t found;     // of a hidden one: the step of the story from which on everybody has used it; -1: none
    const char* out;   // the town that it leads to, if that is on no page of this part: "town" or "town_ura". Within a room: what stands at both ends
};
struct ChapterMark {
    enum Kind : uint8_t { Chest, Item, Card, Key, Save, Heal, Shop, Person, Lock, Star, Pillar, Boss, Joins, Task, Hidden, Treasure } kind;
    int16_t room;
    uint8_t spoiler, count;   // the step from which on it is shown; so many are alike
    int16_t from, to;         // it is there while the story is
    int16_t done, needs;      // GSWF that says that it is done, that has to be set before; -1: none
    int16_t item;             // what it is or holds, 0: not known
    int8_t at, up;            // how far from the left end of its room and from its foot, in hundredths; at -1: not known
    art::Sign sign;
    const char *name, *figure;  // of a person, as the game calls them, and their file in a/
};
struct ChapterCard { int16_t room, card; };  // the first room of the part where an enemy has it, or where it lies

int chapter_room(const char* name);                              // its number, or -1; of one with parts the first
int chapter_room(const char* name, const float (&place)[3]);     // the part that this place is in
const char* chapter_room_name(int room);
inline constexpr const char* kNameless = " ";  // what Words say when there is no name and won't be one; nothing: not yet
void chapter_names(ChapterRoomName::Language language, std::string_view message, const std::function<std::string()>& text, std::map<std::string, std::string, std::less<>>& out);  // the rooms that this message names, by the keys of kRoomNames
std::string chapter_title(const char* room, const float (&place)[3]);  // the message with the name of this part of the town, or nothing
const std::vector<int>& chapter_page(int room);                  // all rooms on the page of this one
std::vector<int> chapter_open(int room, const State& s, int spoilers);  // those of them that the player can have come to
std::pair<float, float> chapter_size(int room, const State& s, int spoilers);  // how wide and high these are together
const ChapterMark* chapter_person(const char* room, std::string_view name, const State& s);  // one that the player needs now, or who serves; null: nobody to look for
int chapter_floor(const char* room, const char* to);             // does a lift to the other room go up (1) or down (-1)? 0: not known
// A way from this place to another room, or to the part of a town with this name: does a map show it? Hidden ones only once they are found, the others once they are open.
// And what is written beside it: the message with a name, a number on the level's page, the number of a chapter, or nothing. `to` null: the hole that begins at this place.
struct ChapterWay { bool shown; std::string text; };
ChapterWay chapter_way(const State& s, int spoilers, const char* room, const float (&place)[3], const char* to);
uint64_t chapter_found(const State& before, const State& now);   // the hidden ways that the player can have come by from one state to the next, as State::found
using Counts = std::array<int, art::kFirstHead>;                 // by art::group()
Counts chapter_counts(int room, const State& s, int spoilers);   // what is still there
std::vector<int> chapter_cards(int room, const State& s);          // the Catch Cards of this part that the player does not know yet, by item
int chapter_fortune(const State& s);                            // which of the fortune teller's texts says what to do now, -1: none
bool chapter_hides(int room, const State& s, int spoilers);      // more than chapter_counts() says

// The tables themselves and the rules for a row of them, for who draws from them (level_map.cpp)
struct ChapterTables {
    std::span<const ChapterRoom> rooms;
    std::span<const ChapterLink> links;
    std::span<const ChapterMark> marks;
};
ChapterTables chapter_tables();
enum class WayIs { Hidden, Shut, Open };  // hidden: nothing may tell of it
WayIs chapter_way_is(const ChapterLink& way, const State& s, int spoilers);
bool chapter_there(const ChapterMark& mark, const State& s, int spoilers);  // is it still there, and may it be shown?
art::Sign chapter_button(const ChapterMark& mark);                 // under which button it is
std::string chapter_written(int from, int to, const State& s);     // what stands at a way: a number, or the message with a name
const char* chapter_number(int room, const State& s);

class ChapterMap {
public:
    // `file`: a file of the disc, asked on the map's own thread. `sign`, `person`: RoomMap's
    ChapterMap(std::function<bool(const std::string& path, std::vector<uint8_t>& out)> file, std::function<ImagePtr(art::Sign)> sign, std::function<ImagePtr(const std::string& figure)> person, Words words = {}, std::function<ImagePtr(int item)> item = {});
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
