// SPDX-License-Identifier: MPL-2.0
#include "map_page.h"

#include <algorithm>
#include <utility>

#include "art/figure.h"
#include "input/remote.h"
#include "live.h"
#include "system/map_hold.h"
#include "system/mods.h"

namespace map_page {
namespace {

constexpr float kTurns = 0.15f;

}  // namespace

std::unique_ptr<hud::LevelPage> make(std::shared_ptr<disc::Partition> disc, art::Larger larger, const hud::Choices& choices) {
    auto page = std::make_unique<hud::LevelPage>(hud::LevelPage::From{[disc, larger] { return art::read_signs(*disc, larger); }, art::read_icons(disc, larger), mods::message,
        [](int item) { return mods::item_name((uint32_t)item); }, [](int item) { return mods::item_icon((uint32_t)item); }, [disc](const std::string& path, std::vector<uint8_t>& out) { return disc->file(path, out); },
        [disc, larger](const std::string& name) { return art::figure_sign(*disc, name, "", art::kSignTall, larger); }});
    page->choose(choices);
    return page;
}

void carry_out(const hud::Order& order) {
    switch (order.what) {
        case hud::Order::Switch:
            mods::set_option("switch", order.value);
            map_hold::close();
            break;
        case hud::Order::Refused: mods::set_option("refused", 1); break;
        case hud::Order::GameMenu: map_hold::holds() ? map_hold::game_menu() : live::controls().tap(input::kMinus); break;
        case hud::Order::OwnMenu: case hud::Order::Leave: map_hold::close(); break;
        default: break;
    }
}

bool Over::step(bool open, bool page_there, const hud::State& state, std::shared_ptr<const hud::Live> live, float seconds) {
    if (open && !std::exchange(open_, open)) plan_ = {};
    open_ = open;
    ground_ = std::clamp(ground_ + (open ? seconds : -seconds) / kTurns, 0.0f, 1.0f);
    if (!open) {
        if (ground_ <= 0) state_ = {}, live_ = nullptr;
        return ground_ > 0;
    }
    state_ = state, live_ = std::move(live);
    hud::Device d;
    d.second = d.front = d.level_page = true, d.phase = hud::Device::kPlaying, d.level_there = page_there;
    plan_ = hud::next(plan_, d, state_, seconds);
    return true;
}

}  // namespace map_page
