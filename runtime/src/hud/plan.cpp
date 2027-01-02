// SPDX-License-Identifier: MPL-2.0
#include "plan.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string_view>

namespace hud {

const char* name(Page p) {
    static constexpr const char* kNames[] = {"none", "black", "title", "level", "dark", "files", "game"};
    static_assert(std::size(kNames) == (size_t)Page::Game + 1);
    return kNames[(size_t)p];
}

namespace {

constexpr float kTurn = 0.1f, kAppear = 0.25f, kTitleAppears = 0.4f;  // seconds from black to the page and back
constexpr float kEffect = 0.3f, kDim = 0.2f, kLongestWait = 0.5f;

bool starts(const char* room, std::string_view with) { return std::string_view(room).starts_with(with); }
bool one_of(const char* room, std::initializer_list<std::string_view> all) {
    return std::ranges::any_of(all, [&](std::string_view a) { return starts(room, a); });
}

bool arcade(const char* room) { return one_of(room, {"mg1_", "mg2_", "mg3_", "mg4_"}); }

// The story goes there between the chapters, in the same rooms that are played in the last one; aa4_01 is the book of the opening.
bool at_bleck(const State& s) {
    constexpr int32_t kCastleOpens = 356, kLastPart = 405;
    return one_of(s.room, {"aa1_", "aa2_", "aa4_"}) || (starts(s.room, "ls") && s.story < (one_of(s.room, {"ls4_11", "ls4_12"}) ? kLastPart : kCastleOpens));
}

Page page_of(const State& s, Page now) {
    switch (s.sequence) {
        case kNone: case kLogo: return Page::Dark;
        case kTitle: return Page::Title;
        case kFiles: return s.files_ground[0] | s.files_ground[1] ? Page::Files : Page::Black;  // it has no colours before it is there and once it has gone
        case kOver: return Page::Black;
        case kGame: case kChange: break;
        default: return Page::Black;
    }
    if (!s.room[0]) return now == Page::None ? Page::Black : now;  // the first one is on its way
    if (arcade(s.room) || s.room == std::string_view("title")) return Page::Title;
    if (at_bleck(s)) return Page::Dark;
    if (starts(s.room, "mac_22") && !strcmp(s.door, "epi_00")) return Page::Black;  // the end
    return one_of(s.room, {"he", "mi", "ta", "sp", "gn", "wa", "an", "ls", "mac_", "dan_", "bos_"}) ? Page::Level : Page::Black;  // the credits
}

float towards(float from, float to, float most) { return from < to ? std::min(from + most, to) : std::max(from - most, to); }

// How dark the game's fades make the page
float game_black(const Plan& p, const State& s, float seconds, float& effect) {
    const bool leaves = s.sequence == kChange || s.card;
    const bool closes = s.effect == 1 || (!s.effect && s.sequence == kChange && p.effect > 0);
    effect = towards(p.effect, closes, seconds / kEffect);
    if (leaves && (p.changing || s.went_black)) return 1;
    return std::max(s.covered, effect);
}

}  // namespace

bool reads(const Device& d) { return d.second && !d.on_tv; }

Plan next(const Plan& was, const Device& d, const State& s, float seconds) {
    if (!d.second || d.on_tv || !d.front) return {};
    if (d.dark) {
        Plan p;
        p.page = Page::Black, p.loads = s.loads;
        return p;
    }
    const bool follows = reads(d) && d.known && d.phase == Device::kPlaying && !d.menu, plays = follows && s.steps;
    Plan p = was;
    if (was.page == Page::None || (follows && s.loads != was.loads)) p = {}, p.page = Page::Black;  // a new window, another moment of the game
    if (was.page == Page::None || !d.menu) p.loads = s.loads;
    if (!follows) p.own = std::max(p.own, was.black);

    const float games = plays ? game_black(p, s, seconds, p.effect) : 0;
    const bool leaves = plays && (s.sequence == kChange || s.card), covered = p.page == Page::Black || was.black >= 1 || std::max(games, p.own) >= 1 || (plays && s.went_black);
    p.changing = leaves && (p.changing || games >= 1);

    // Before the game's first step, or its first after a state was loaded, the page stays.
    p.ends = plays && s.sequence == kGame && !s.card && (s.show == State::kEnding || (p.ends && s.held));
    Page page = plays ? page_of(s, p.page) : follows ? p.page : Page::Title;
    if (plays && (s.card || s.show || p.ends)) page = Page::Game;
    if (page == Page::Level && !d.level_page) page = Page::Title;
    const char* const room = !plays && page == Page::Level ? p.room : page == Page::Level && !leaves && s.in_room() ? s.room : "";
    const bool turns = page != p.page, moves = strcmp(room, p.room);
    p.wants_game = page == Page::Game || p.page == Page::Game;
    if (turns && page == Page::Game && (!covered || !d.game_there)) {
        if (d.game_there) p.page = page, p.room[0] = 0;  // at once: it has begun on the first display
        else if (s.card && !covered) p.own = towards(p.own, 1, seconds / kTurn);
    } else if ((turns || (moves && p.room[0])) && !covered) {
        // Another page or room comes only while nothing is seen: with the game's fade, or without one with ours.
        if (!leaves && s.sequence != kOver) p.own = towards(p.own, 1, seconds / kTurn);
    } else if (turns || moves) {
        p.page = page, p.waited = 0;
        if (turns || room[0]) p.own = games < 1 && !(plays && s.went_black);  // below the game's fade it comes with that one
        char now[sizeof p.room] = {};
        strncpy(now, room, sizeof now - 1);
        memcpy(p.room, now, sizeof now);
    } else if (p.own >= 1 && page == Page::Level && !d.level_there && p.waited < kLongestWait) {
        p.waited += seconds;  // it comes as a whole
    } else {
        p.own = towards(p.own, 0, seconds / (p.page == Page::Title ? kTitleAppears : kAppear));
    }
    const bool shared = p.page == Page::Game;  // the game's fades are in its picture
    p.fade = plays && !shared ? s.fade : Fade{};
    p.black = p.page == Page::Black ? 1 : shared ? p.own : std::max(games, p.own);
    p.plain = p.page == Page::Black ? 1 : shared || games <= s.covered ? p.own : std::max(p.own, games);
    if (plays && page == Page::Level && p.page == page && (p.black >= 1 || !strcmp(p.room, s.room))) p.figures = {s.chapter(), s.part(), s.shown_hp, s.shown_most_hp, s.shown_score, s.next_score, s.shown_coins};

    const bool stands = plays && (s.moment == Moment::Home || s.menu == kPlusMenu || s.menu == kMinusMenu || s.menu == kQuickMenu);
    p.touch = !plays || p.page != Page::Level || page != p.page || strcmp(p.room, s.room) || p.black >= 0.5f ? Touch::None : stands ? Touch::Menus : Touch::All;
    p.dim = p.page == Page::Level ? towards(p.dim, stands, seconds / kDim) : 0;
    return p;
}

}  // namespace hud
