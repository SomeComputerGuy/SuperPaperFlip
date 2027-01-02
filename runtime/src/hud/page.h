// SPDX-License-Identifier: MPL-2.0
// The page of a level on the second screen: what is on it, where, and what a touch there means. Whoever shows it only draws the pieces.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../art/icons.h"
#include "../art/signs.h"
#include "hands.h"
#include "live.h"
#include "plan.h"
#include "raster.h"

namespace hud {

// The app's own words on it, in the player's language (LevelPage.java has them in this order).
enum class Word : uint8_t { Hp, Score, Coins, Pixls, Items, GameMenu, Settings, TapAgain, Close, WhatNext,
                            People, Shops, Things, Save, Places, Cards, Shown, Hidden, RoomMap, LevelMap, Guide,
                            KeyHere, KeyLetter, KeyStory, KeyPale, KeyLands, KeyHalf, KeyThings, KeyPlaces, KeyCards, KeyCounts,
                            HandMove, HandZoom, HandMap, HandMario, HandLetter, HandRow, HandBack, HandGuide,
                            MarkChest, MarkItem, MarkCard, MarkTreasure, MarkSave, MarkHeal, MarkShop, MarkInn, MarkFortune, MarkCardShop, MarkCook, MarkBar,
                            MarkPerson, MarkLock, MarkStar, MarkPillar, MarkBoss, MarkJoins, MarkTask, MarkSecret, MarkChapter, MarkWay, MarkUse, kWords, None = kWords };

struct Piece {
    enum Kind : uint8_t {
        Picture,   // which: Image::id
        Plate,     // a rounded rectangle; size: how round
        Text,      // which: LevelPage::text(); as large as `size`, or smaller to fit in
        Words,     // which: Word; the same. From bit 8 on another one that belongs to it, "People: hidden"; count: in so many lines
        Paragraph, // as Text, in as many lines as it takes
        Field,     // what follows is seen only in this rounded rectangle, until
        End,
        Label,
        NamedLabel
    };
    Kind kind = End;
    float x = 0, y = 0, w = 0, h = 0;  // in pixels of the display
    float alpha = 1;
    uint32_t colour = 0;
    int which = 0;
    float size = 0;
    int align = 0;       // -1 left, 0 middle, 1 right
    int count = 1;       // of a picture, more than one: so many of them are there, a number says it
    ImagePtr image;
};

// What is read aloud to who doesn't see the page, and what can be done with it.
struct Spoken {
    int id;              // the same as long as it is the same thing
    float x, y, w, h;    // in pixels of the display
    Word word;           // or None
    int text;            // LevelPage::text(), or -1
    int state;           // 0: off, 1: on, -1: neither
    bool taps;
};

// What whoever hands in a touch has to do for it.
struct Order {
    enum What : uint8_t {
        Nothing,
        Switch,    // the game's step takes it: mods' "switch" with `value`
        Refused,   // mods' "refused"
        GameMenu,  // the button for the game's own menu is pressed
        OwnMenu,   // the app's menu opens or closes
        Filters,   // `value` is kept for the next start: Choices::hidden
        Leave,
    } what = Nothing;
    int value = 0;
    enum Sound : uint8_t { Silent, Cursor, Decide, Cancel } sound = Silent;  // of the app's menus
};

// What the player has chosen for the page.
constexpr int kSpoilers = 3;
struct Choices {
    int spoilers = 0;      // 0: what the game shows by itself. 1: also tasks, bosses and who joins, and that a room hides more. 2: all of it
    uint32_t hidden = 0;   // a bit for each art::Sign that is not shown
    bool boss_hp = false;  // a bar for each boss that was hit
};

enum class Finger : uint8_t { Down, Moves, Up, Lost };

class LevelPage {
public:
    // Asked on the page's own threads, but for the names: these in show().
    struct From {
        std::function<art::Signs()> signs;
        art::Icons icons;
        std::function<std::string(std::string_view key)> message;  // of the game, in its language
        std::function<std::string(int item)> name;
        std::function<int(int item)> icon;
        std::function<bool(const std::string& path, std::vector<uint8_t>& out)> file;  // of the disc
        std::function<art::Picture(const std::string& name)> figure{};                 // one of a/, as high as a sign
    };
    explicit LevelPage(From from);
    ~LevelPage();
    // The app's thread, for each picture of the page. w and h: of the display. The pieces are there until the next one.
    const std::vector<Piece>& show(const Plan& plan, const State& s, const std::shared_ptr<const Live>& live, float w, float h, float seconds);
    void choose(const Choices& c);
    Order touch(Finger what, float x, float y, int fingers = 1, float apart = 0);
    void wheel(float steps, float x, float y);
    void hand(bool on, const Marks& marks = {});
    bool handed() const;
    Order steer(const Hands& hands, float seconds);
    const std::string& text(int which) const;
    std::vector<Spoken> spoken();

    bool there() const;                                          // the last show() had all it needs; maps are drawn beside it
    void finish();                                               // waits for what is being drawn (tools)
    std::string describe() const;                                // in words what can be touched (tools)
    std::string map() const;
    bool find(const std::string& button, float& x, float& y) const;  // the middle of one (tools)

private:
    struct Body;
    std::unique_ptr<Body> body_;
};

}  // namespace hud
