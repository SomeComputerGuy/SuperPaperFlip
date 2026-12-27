// The game's speech bubbles and boxes are small pictures of flat shapes, with steps along their edges when they are
// shown large.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace shapes {

constexpr uint32_t kSteps = 2;         // each doubles the size
constexpr int kTimes = 1 << kSteps;

// A rectangle with round corners, in texels. It may go on outside of its picture.
struct Round {
    float left, top, right, bottom, radius;
};

// One flat colour of a piece, red in the lowest byte. One without alpha takes away what lies below it.
struct Layer {
    Round shape;
    uint32_t color;
};

// The tail of a speech bubble: two straight lines from the upper edge of the picture to a round tip.
struct Tail {
    float left, right;  // where they start
    float x, y;         // where they would meet
    float radius;       // of the tip
    uint32_t color;
};

// All give a picture kTimes as wide and high as the piece, w * h texels, red in the lowest byte.
// A piece of round corners: exact circles, from the lowest layer to the highest.
std::vector<uint32_t> paint(std::span<const Layer> layers, int w, int h);
std::vector<uint32_t> paint(const Tail& tail, int w, int h);

// Whether the game's picture with this hash (gx::TextureName::texture) is a piece that is drawn anew. All discs have the same ones.
bool known(uint64_t hash);
// The bytes of that piece kTimes as large, then each time half as large; the last one is `texels`, the original.
std::vector<uint8_t> levels(uint64_t hash, const uint32_t* texels, int w, int h);

}  // namespace shapes
