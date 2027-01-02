// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <memory>

#include "art/picture.h"
#include "disc/partition.h"
#include "hud/page.h"

namespace map_page {

std::unique_ptr<hud::LevelPage> make(std::shared_ptr<disc::Partition> disc, art::Larger larger, const hud::Choices& choices);
void carry_out(const hud::Order& order);

class Over {
public:
    bool step(bool open, bool page_there, const hud::State& state, std::shared_ptr<const hud::Live> live, float seconds);
    const std::vector<hud::Piece>& show(hud::LevelPage& page, float w, float h, float seconds) const { return page.show(plan_, state_, live_, w, h, seconds); }
    float ground() const { return ground_; }
    float page() const { return ground_ * (1 - plan_.black); }

private:
    hud::Plan plan_;
    hud::State state_{};
    std::shared_ptr<const hud::Live> live_;
    float ground_ = 0;
    bool open_ = false;
};

}  // namespace map_page
