// SPDX-License-Identifier: MPL-2.0
// The room around the player as it is now: what one can run into and who and what is there. Read from the game's memory, so that what a
// switch, a bridge or a house has changed is in it.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "state.h"

namespace hud {

struct Box {
    float low[3] = {1, 1, 1}, high[3] = {0, 0, 0};
    bool there() const { return low[0] <= high[0]; }
    void add(const float* p);
    float middle(int axis) const { return (low[axis] + high[axis]) / 2; }
};

struct Triangle { float at[3][3]; };  // the outer side looks along (b - a) x (c - a)
struct Shape {
    enum : uint32_t { Ignored = 0x1, Off = 0x80, Water = 0x300, Ladder = 0x400, Spikes = 0x4, Abyss = 0x2000, Nowhere = 0x80000, Cloud = 0x100000, OnlyDeep = 0x20000000, OnlyFlat = 0x40000000, Object = 0x80000000 };
    std::string name;
    uint32_t attributes = 0;
    bool on = false;
    std::vector<Triangle> triangles;
    Box box;
    // Does the player run into it, in 3D or 2D? Without what belongs to blocks: some of these are not to be seen.
    bool counts(bool deep) const { return on && !triangles.empty() && !(attributes & (Ignored | Off | Abyss | Nowhere | Object | (deep ? OnlyFlat : OnlyDeep))); }
};

struct Live {
    char room[32] = {};
    uint64_t look = 0;                 // of all that stands still: the same number, the same map
    std::vector<std::shared_ptr<const Shape>> shapes;
    std::vector<bool> moves;           // which of them
    std::vector<int> parents;          // what each belongs to, among those before it; -1: nothing
    struct Way { enum Kind : uint8_t { Door, Pipe, Lift } kind; std::string shape[2], name, room, to; };  // its shape in 2D and in 3D; the game's name for it, the room it leads to and the way there
    std::vector<Way> ways;             // those that the game has switched on
    struct Thing { enum Kind : uint8_t { Person, Keeper, Chest, Save, Place, Item } kind; float place[3]; int flag; std::string name, figure; int sort = 0; };  // flag: the GSWF that says that it is done, or -1. figure: a person's file in a/. sort: of a keeper the game's number for the service, of a place its number in Addresses::places
    std::vector<Thing> things;         // without what isn't to be seen

    Box box(const std::string& shape) const;  // with all that belongs to it
};

class LiveReader {
public:
    std::shared_ptr<const Live> read(const Addresses& from, const State& s);  // once in each step; null: no room
    void forget() { known_.clear(), last_ = nullptr; }
private:
    struct Known { uint64_t place; int still; std::shared_ptr<const Shape> shape; };
    std::unordered_map<uint32_t, Known> known_;
    std::shared_ptr<const Live> last_;
    int wait_ = 0;
};

}  // namespace hud
