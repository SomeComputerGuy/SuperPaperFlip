// SPDX-License-Identifier: MPL-2.0
// The Pure Hearts as they are at the end of a chapter: the game's glass heart that turns, with little hearts inside.
#pragma once
#include <array>
#include <memory>

#include "picture.h"

namespace art {

constexpr int kPureHearts = 8;  // red, orange, yellow, green, light blue, blue, purple, white

constexpr float kHeartTurn = 90;  // frames, after which they look the same again

class HeartArt {
public:
    // eff/effdata.dat and eff/effdata.tpl; pictures of `wide` x `tall`
    HeartArt(const Bytes& models, const Bytes& textures, int wide, int tall);
    ~HeartArt();
    bool good() const { return parts_ != nullptr; }  // false: the files are others
    std::array<Picture, kPureHearts> at(float frame) const;  // empty: the files are damaged

private:
    struct Parts;
    std::unique_ptr<const Parts> parts_;
    int wide_, tall_;
};

}  // namespace art
