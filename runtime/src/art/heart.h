// SPDX-License-Identifier: MPL-2.0
// The Pure Hearts as they are at the end of a chapter: the game's glass heart that turns, with little hearts inside.
#pragma once
#include <memory>

#include "picture.h"

namespace art {

constexpr int kPureHearts = 8;
constexpr uint32_t kHeartColours[kPureHearts] = {0xFF383CEF, 0xFF0086FF, 0xFF00E7FF, 0xFF30CB55, 0xFFFBAA00, 0xFFF16130, 0xFFFF5D96, 0xFFFFFFFF};  // as in a Picture

constexpr float kHeartTurn = 90;  // frames, after which they look the same again

class HeartArt {
public:
    // eff/effdata.dat and eff/effdata.tpl; pictures of `wide` x `tall`
    HeartArt(const Bytes& models, const Bytes& textures, int wide, int tall, const Larger& larger = {});
    ~HeartArt();
    bool good() const { return parts_ != nullptr; }  // false: the files are others
    uint64_t textures() const { return textures_; }  // a hash of those that it is made with
    // A heart of any colour: `own` is drawn first, then `tint` times the colour is added to it. Empty: the files are damaged.
    struct Pictures {
        Picture own, tint;
    };
    Pictures at(float frame) const;

private:
    struct Parts;
    std::unique_ptr<const Parts> parts_;
    int wide_, tall_;
    uint64_t textures_ = 0;
};

}  // namespace art
