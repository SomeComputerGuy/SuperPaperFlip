// SPDX-License-Identifier: MPL-2.0
#include "plan.h"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace hud {

namespace {

constexpr float kTurn = 0.1f, kAppear = 0.25f, kTitleAppears = 0.4f;  // seconds from black to the page and back
constexpr float kEffect = 0.3f, kDim = 0.2f;

bool starts(const char* room, std::string_view with) { return std::string_view(room).starts_with(with); }
bool one_of(const char* room, std::initializer_list<std::string_view> all) {
    return std::ranges::any_of(all, [&](std::string_view a) { return starts(room, a); });
}

// The scenes that run when nobody touches the title, and the way back to it
bool idles(const State& s) {
    const char* const room = s.sequence == kChange && s.next[0] ? s.next : s.room;
    return room == std::string_view("title") || starts(room, "aa4_01") || (starts(s.room, "ls4_12") && !strcmp(s.door, "prorogue4"));
}
bool arcade(const char* room) { return one_of(room, {"mg1_", "mg2_", "mg3_", "mg4_"}); }

// The story goes there between the chapters, in the same rooms that are played in the last one.
bool at_bleck(const State& s) {
    constexpr int32_t kCastleOpens = 356, kLastPart = 405;
    return one_of(s.room, {"aa1_", "aa2_"}) || (starts(s.room, "ls") && s.story < (one_of(s.room, {"ls4_11", "ls4_12"}) ? kLastPart : kCastleOpens));
}

Page page_of(const State& s, Page now) {
    switch (s.sequence) {
        case kNone: case kLogo: case kTitle: case kFiles: return Page::Title;
        case kOver: return Page::Black;
        case kGame: case kChange: break;
        default: return Page::Black;
    }
    if (idles(s)) return Page::Title;
    if (!s.room[0]) return now == Page::None ? Page::Black : now;  // the first one is on its way
    if (arcade(s.room)) return Page::Title;
    if (at_bleck(s)) return Page::Dark;
    if (starts(s.room, "mac_22") && !strcmp(s.door, "epi_00")) return Page::Black;  // the end
    return one_of(s.room, {"he", "mi", "ta", "sp", "gn", "wa", "an", "ls", "mac_", "dan_", "bos_"}) ? Page::Level : Page::Black;  // the credits
}

float towards(float from, float to, float most) { return from < to ? std::min(from + most, to) : std::max(from - most, to); }

// How dark the game's fades make the page
float game_black(const Plan& p, const State& s, float seconds, float& effect) {
    const bool leaves = s.sequence == kChange || s.card, inside = s.sequence == kChange || s.sequence == kGame;
    if (p.page == Page::Title && (idles(s) || !inside)) return effect = 0;
    const bool closes = s.effect == 1 || (!s.effect && s.sequence == kChange && p.effect > 0);
    effect = towards(p.effect, closes, seconds / kEffect);
    if (leaves && (p.changing || s.went_black)) return 1;
    // light fades count only where the room goes: elsewhere they would flash
    return std::max(leaves || s.sequence == kOver || s.moment == Moment::Door ? s.covered : s.dark, effect);
}

}  // namespace

bool reads(const Device& d) { return d.second && !d.on_tv && d.level_page; }

Plan next(const Plan& was, const Device& d, const State& s, float seconds) {
    if (!d.second || d.on_tv || !d.front) return {};
    if (d.dark) {
        Plan p;
        p.page = Page::Black;
        return p;
    }
    const bool follows = reads(d) && d.phase == Device::kPlaying && !d.menu, plays = follows && s.steps;
    Plan p = was;
    if (was.page == Page::None || (follows && s.loads != was.loads)) p = {}, p.page = Page::Black;  // a new window, another moment of the game
    p.loads = s.loads;
    if (!follows) p.own = std::max(p.own, was.black);

    const float games = plays ? game_black(p, s, seconds, p.effect) : 0;
    const bool leaves = plays && (s.sequence == kChange || s.card), covered = p.page == Page::Black || std::max(games, p.own) >= 1 || (plays && s.went_black);
    p.changing = leaves && (p.changing || games >= 1);

    // Before the game's first step, or its first after a state was loaded, the page stays.
    const Page page = plays ? page_of(s, p.page) : follows ? p.page : Page::Title;
    const char* const room = !plays && page == Page::Level ? p.room : page == Page::Level && !leaves && s.in_room() ? s.room : "";
    const bool turns = page != p.page, moves = strcmp(room, p.room);
    if ((turns || (moves && p.room[0])) && !covered) {
        // Another page or room comes only while nothing is seen: with the game's fade, or without one with ours.
        if (s.card || (!leaves && s.sequence != kOver)) p.own = towards(p.own, 1, seconds / kTurn);
    } else if (turns || moves) {
        p.page = page;
        if (turns || room[0]) p.own = 1;
        char now[sizeof p.room] = {};
        strncpy(now, room, sizeof now - 1);
        memcpy(p.room, now, sizeof now);
    } else if (s.card && plays) {
        p.own = 1;
    } else {
        p.own = towards(p.own, 0, seconds / (p.page == Page::Title ? kTitleAppears : kAppear));
    }
    p.black = p.page == Page::Black ? 1 : std::max(games, p.own);
    if (plays && page == Page::Level && p.page == page && (p.black >= 1 || !strcmp(p.room, s.room))) p.figures = {s.chapter(), s.part(), s.shown_hp, s.shown_most_hp, s.shown_score, s.next_score, s.shown_coins};

    const bool stands = plays && (s.moment == Moment::Home || s.menu == kPlusMenu || s.menu == kMinusMenu || s.menu == kQuickMenu);
    p.touch = !plays || p.page != Page::Level || page != p.page || strcmp(p.room, s.room) || p.black >= 0.5f ? Touch::None : stands ? Touch::Menus : Touch::All;
    p.dim = p.page == Page::Level ? towards(p.dim, stands, seconds / kDim) : 0;
    return p;
}

}  // namespace hud
