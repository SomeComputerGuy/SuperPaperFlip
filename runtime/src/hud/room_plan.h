// SPDX-License-Identifier: MPL-2.0
// Draws the ground of a room as a map, from above or as a side view, storey by storey. From Paint Splash.
#pragma once
#include <array>
#include <cstdint>
#include <limits>
#include <vector>

#include "raster.h"

namespace hud {

enum AreaKind : uint8_t { Floor, Cloud, Ladder, Water, Spikes, Obstacle };
constexpr int kAreaKinds = Obstacle + 1;

constexpr float kLeast = -std::numeric_limits<float>::max(), kMost = std::numeric_limits<float>::max();
constexpr uint32_t kPaper = 0xB79A6B, kPath = 0x5A4630;
constexpr int kSteps = 9;
using Tones = std::array<uint32_t, 3>;

inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
uint32_t mix(uint32_t a, uint32_t b, float t);

// In tenths of the game's measure: Paint Splash's rooms are that much smaller.
struct Ground {
    std::vector<float> floor;  // triangles, nine numbers each: x, height, z. Of a side view: x, 0, how far down
    std::vector<AreaKind> kinds;
    void add(const float (&corners)[9], AreaKind kind) { floor.insert(floor.end(), corners, corners + 9), kinds.push_back(kind); }
    bool near(float x, float z) const;
};

struct RoomPlan;

class Storeys {
public:
    enum Fate : uint8_t { Own, High, Over, Other };
    static constexpr float kSlack = 1;
    Storeys() = default;
    explicit Storeys(const Ground& room);
    const std::vector<float>& cuts() const { return cuts_; }
    int floors() const { return floors_; }
    int storey(float x, float y, float z, int was, float slack) const;
    bool hides(const RoomPlan& plan, float x, float y, float z) const;
    std::vector<uint8_t> fate(int storey) const;

private:
    int next(int cell, int entry) const;
    int under(float x, float y, float z) const;
    void divide();

    std::vector<AreaKind> kinds_;
    float x0_ = 0, z0_ = 0;
    int w_ = 0, d_ = 0, floors_ = 0;
    std::vector<int> first_, face_;
    std::vector<float> high_, base_, cuts_;
};

struct RoomPlan {
    ImagePtr image;
    std::vector<uint8_t> fate;
    int storey = 0;
    float scale = 1, x = 0, z = 0;

    float px(float world_x) const { return (world_x - x) * scale; }
    float py(float world_z) const { return (world_z - z) * scale; }
};

Rect extent(const Ground& room);
struct Stand { float x, z, tall; };  // a sign that stands at this place of the map, and how high it is in pixels
// `fate`: of a side view, which parts belong to the player's own depth (Storeys::Own) and which not (Other); null: seen from above
RoomPlan room_plan(const Ground& room, Rect extent, const Storeys& storeys, int storey, const std::vector<uint8_t>* fate, const Tones& tones, float w, float h, float unit, const std::vector<Stand>& stands = {});
// The whole of a side view as a picture of at most this size, with nothing around it and all of it alike.
RoomPlan small_plan(const Ground& room, Rect extent, const Tones& tones, float w, float h, float unit);

// Into a picture that is there already: `scale` pixels to a unit of the ground, `x` and `z` at its upper left corner. `fate`: what is Storeys::Other is drawn lighter.
void paint_ground(Raster& to, const Ground& room, float scale, float x, float z, const std::vector<uint8_t>* fate, const Tones& tones, float unit, bool side);

}  // namespace hud
