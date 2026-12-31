// SPDX-License-Identifier: MPL-2.0
// The rooms as the disc has them: the ways between them, what is in them and when, from the scripts that build a room, and the shapes that
// the player walks on. Nothing of it is in the app; it is read on the player's device from the player's disc.
#pragma once
#include <bitset>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "../recomp/program.h"
#include "../system/natives.h"

namespace hud {

constexpr size_t kStorySteps = 440;  // GSW(0) is less

// When the script comes there. The game's state decides everything else about it while the player is in the room.
struct When {
    std::bitset<kStorySteps> story;
    struct Flag { uint16_t number; bool set; bool operator==(const Flag&) const = default; };
    std::vector<Flag> flags;  // GSWF, all of them
    bool sure = true;         // false: only if something else is so, which is not known here
    bool later = false;       // not when the room is entered, but when something happens in it
};

struct Box {
    float low[3] = {1, 1, 1}, high[3] = {0, 0, 0};
    bool there() const { return low[0] <= high[0]; }
    void add(const float (&p)[3]);
};

struct Way {
    enum Kind : uint8_t {
        Door, Pipe, Lift,
        House,   // to the inside, in the same room
        Hidden,  // comes when Tippi points there
        Script   // the room is left without a door
    };
    Kind kind;
    int row = -1;            // in the room's table of doors or pipes: the bit in State::doors_on, pipes_on
    int direction = 0;       // of a pipe: 0 down, 1 up, 2 left, 3 right
    std::string name, other;  // other: its right leaf
    std::string shape[2];    // in 2D and in 3D
    std::string room, door;  // where it leads; empty: the script finds it out
    Box box[2];              // of the shapes (place())
    When when;
    struct Switch { bool on; When when; };
    std::vector<Switch> switches;  // what turns it on and off
};

struct Thing {
    enum Kind : uint8_t { Block, Chest, Lock, Save, Star, Switch, Peg, Yellow, Spring, Cloud, Item, Person, Shop, Enemy };
    Kind kind;
    std::string name;  // of a shop: the keeper's
    int type = 0;      // of a block (0x8000: not to be seen), a switch or an enemy (template)
    int item = 0;      // item number; -1: one of several
    float place[3] = {};
    bool placed = false;
    int flag = -1;     // GSWF that says that it is done
    When when;
};

struct Room {
    std::string name, file;  // of the map; several rooms may share one
    std::vector<Way> ways;
    std::vector<Thing> things;
};

// The rooms of a program. Room by room, as a chapter needs them; any thread, but one at a time.
class Rooms {
public:
    Rooms();
    ~Rooms();
    // false: this is not the program we know. `program` has to stay
    bool open(const recomp::Program& program, const console::Map& map, std::string& err);
    const std::vector<std::string>& names() const;
    bool read(const std::string& name, Room& out) const;  // false: there is none
private:
    struct Scripts;
    std::unique_ptr<Scripts> scripts_;
};

// The enemies of a room's setup file (setup/<room>.dat)
bool add_enemies(const std::vector<uint8_t>& setup, Room& room);

struct Triangle { float at[3][3]; };
struct Shape {
    std::string name;
    int parent;           // among the shapes, -1: none
    uint32_t attributes;  // of the ground, as the game has them
    uint8_t side;         // which one counts: 0 front, 1 back, 2 both, 3 none
    std::vector<Triangle> triangles;  // the outer side looks along (c - a) x (b - a)
};
// What one runs into in a room's file (map/<name>.bin), in the measure of the player's place
bool read_shapes(const std::string& name, const std::vector<uint8_t>& packed, std::vector<Shape>& out, std::string& err);
// Finds the shapes of the room's ways. Doors and pipes without any are left over from the game's making and go.
void place(Room& room, const std::vector<Shape>& shapes);

}  // namespace hud
