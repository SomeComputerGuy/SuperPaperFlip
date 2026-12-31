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
    uint32_t look = 0;                 // another number when something that stands still has changed
    std::vector<std::shared_ptr<const Shape>> shapes;
    std::vector<bool> moves;           // which of them
    std::vector<int> parents;          // what each belongs to, among those before it; -1: nothing
    struct Being { std::string name; float place[3]; bool hidden; };
    std::vector<Being> people, objects, items;

    Box box(const std::string& shape) const;  // with all that belongs to it
    const Being* find(const std::vector<Being>& all, const std::string& name) const;
};

class LiveReader {
public:
    std::shared_ptr<const Live> read(const Addresses& from, const State& s);  // once in each step; null: no room
private:
    struct Known { uint64_t corners; int still; std::shared_ptr<const Shape> shape; };
    std::unordered_map<uint32_t, Known> known_;
    std::shared_ptr<const Live> last_;
    int wait_ = 0;
    uint32_t look_ = 0;
};

}  // namespace hud
