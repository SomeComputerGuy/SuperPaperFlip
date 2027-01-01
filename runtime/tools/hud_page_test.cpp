// SPDX-License-Identifier: MPL-2.0
// The level's page on the second screen: what is on it and what a touch does.
#include <algorithm>
#include <cstring>

#include "hud/page.h"
#include "system/mods.h"
#include "system_test.h"

namespace {

using namespace hud;

struct Shown {
    LevelPage page{{[] {
                        art::Signs signs;
                        for (art::Picture& p : signs) p.w = p.h = 8, p.pixels.assign(64, 0xFF0000FF);
                        return signs;
                    },
                    [](int) { return art::Picture{4, 4, std::vector<uint32_t>(16, ~0u)}; }, [](std::string_view key) { return key == "place_town_02" ? "Place" : "<" + std::string(key) + ">"; }, [](int item) { return "item " + std::to_string(item); },
                    [](int item) { return item; }, [](const std::string& text) { return text; },
                    [](const std::string& path, std::vector<uint8_t>& out) {
                        using namespace std::string_literals;
                        const std::string text = path == "msg/US/global.txt" ? "place_town_02\0Flipside\0"s : path == "msg/FR/global.txt" ? "a\0b\0place_town_02\0Place\0"s
                                                 : path == "msg/FR/machi.txt" ? "fortune_teller_000\0<!STG>\nJe vois\n<k>\nune porte\xE8\n\0fortune_teller_001\0autre\0"s : ""s;
                        out.assign(text.begin(), text.end());
                        return !text.empty();
                    }}};
    Plan plan;
    Device device;
    State s{};
    std::vector<Piece> all;

    Shown() {
        device.second = device.front = device.level_page = true, device.phase = Device::kPlaying;
        s.steps = 1, s.moment = Moment::Play, s.sequence = kGame, s.stage = 2, strcpy(s.room, "he1_01");
        s.characters = 1, s.pixl = 0, s.items[0] = 80, s.items[3] = 81, s.shown_hp = 7, s.shown_most_hp = 10;
        run(60);
    }
    void run(int times = 1, float w = 1240, float h = 1080) {
        for (int i = 0; i < times; i++) page.finish(), plan = next(plan, device, s, 1 / 60.0f), all = page.show(plan, s, nullptr, w, h, 1 / 60.0f);
    }
    bool has(const std::string& what) const { return (" " + page.describe() + " ").find(" " + what + " ") != std::string::npos; }
    Order tap(const std::string& button) {
        float x = -1, y = -1;
        page.find(button, x, y);
        page.touch(Finger::Down, x, y);
        const Order o = page.touch(Finger::Up, x, y);
        run(20);
        return o;
    }
    bool says(const std::string& text) const {
        return std::ranges::any_of(all, [&](const Piece& p) { return p.kind == Piece::Text && page.text(p.which) == text; });
    }
};

void shows() {
    Shown t;
    check(t.says("1-1") && t.says("<place_stg1_1>") && t.says("7 / 10"), "the part of the story, the place, HP " + t.page.describe());
    check(t.has("character.216") && !t.has("character.217") && !t.has("pixls"), "only who has joined is there");
    t.s.characters = 3, t.s.pixls = 1, t.run();
    check(t.has("character.217") && !t.has("pixls"), "Peach has joined; Tippi is no Pixl to choose");
    t.s.pixls = 7, t.run();
    check(t.has("pixls"), "the first Pixl has");
    const auto right = [&] {
        float most = 0;
        for (const Piece& p : t.all) most = std::max(most, p.x + p.w);
        return most;
    };
    check(right() == 1240, "all of it is on the display");
    t.run(1, 1920, 1080);
    check(right() == 1920 && t.has("settings"), "it fills a wider one");
    strcpy(t.s.room, "mac_02"), strcpy(t.s.door, "dokan_2"), t.run(60);
    check(t.says("<place_town_02_out>") && !t.says("1-1"), "in the towns the name goes by the door, too");
}

void switches() {
    Shown t;
    t.s.characters = 3, t.s.pixls = 7, t.run();
    Order o = t.tap("character.217");
    check(o.what == Order::Switch && o.value == (217 | mods::kAloud), "another character");
    check(t.tap("character.216").what == Order::Refused, "the one who is there is refused");
    t.s.moment = Moment::Scene, t.run();
    check(t.tap("character.217").what == Order::Nothing && t.tap("character.216").what == Order::Nothing, "in a scene nothing happens and nothing is heard");
    t.s.moment = Moment::Play, t.run();
    o = t.tap("pixls");
    check(o.what == Order::Nothing && o.sound == Order::Decide && t.has("pixl.221") && t.has("pixl.222") && !t.has("pixl.223") && t.says("item 221"), "the Pixls that are there, with their names " + t.page.describe());
    o = t.tap("pixl.222");
    check(o.what == Order::Switch && o.value == (222 | mods::kAloud) && !t.has("pixl.222"), "one is chosen and the list closes");
    t.tap("pixls"), o = t.tap("close");
    check(o.what == Order::Nothing && o.sound == Order::Cancel && !t.has("pixl.221"), "or it is closed");
}

void items() {
    Shown t;
    t.tap("items");
    check(t.has("item.1") && t.has("item.4") && !t.has("item.2"), "the items in the bag " + t.page.describe());
    check(t.tap("item.4").what == Order::Nothing && t.has("item.4!"), "the first tap only marks it");
    Order o = t.tap("item.1");
    check(o.what == Order::Nothing && t.has("item.1!") && t.has("item.4"), "one on another item, too");
    o = t.tap("item.1");
    check(o.what == Order::Switch && o.value == (80 | mods::kAloud) && !t.has("item.1"), "the second one uses it");
    t.tap("items"), t.tap("item.1"), t.run(300);
    check(t.has("item.1") && t.tap("item.1").what == Order::Nothing, "after a while it has to be marked again");
    t.s.items[0] = 90, t.run();
    check(t.tap("item.1").what == Order::Nothing, "also when another item has come to its place");
    t.s.moment = Moment::Scene, t.run();
    check(t.tap("item.1").what == Order::Nothing, "none in a scene");
    strcpy(t.s.room, "he1_02"), t.run(60);
    check(!t.has("item.1"), "another room closes the list");
}

void fingers() {
    Shown t;
    t.s.characters = 3, t.run();
    float x = 0, y = 0, far_x = 0, far_y = 0;
    t.page.find("character.217", x, y), t.page.find("settings", far_x, far_y);
    const std::vector<Piece> still = t.all;
    t.page.touch(Finger::Down, x, y), t.run();
    check(t.all.size() == still.size() && !std::ranges::equal(t.all, still, {}, &Piece::w, &Piece::w), "a button is smaller while it is held");
    t.page.touch(Finger::Moves, far_x, far_y), t.run();
    check(std::ranges::equal(t.all, still, {}, &Piece::w, &Piece::w) && t.page.touch(Finger::Up, far_x, far_y).what == Order::Nothing, "sliding off ends it");
    t.page.touch(Finger::Down, x, y), t.page.touch(Finger::Lost, 0, 0);
    check(t.page.touch(Finger::Up, x, y).what == Order::Nothing, "so does another finger");
    check(t.tap("settings").what == Order::OwnMenu && t.tap("menu").what == Order::GameMenu, "the two menus");
    t.device.menu = true, t.run();
    check(t.has("settings") && !t.has("character.217") && t.tap("character.217").what == Order::Nothing && t.tap("settings").what == Order::OwnMenu, "over an open menu only what closes it");
    t.device.menu = false, t.s.moment = Moment::Menu, t.s.menu = kPlusMenu, t.run();
    check(t.tap("menu").what == Order::GameMenu && !t.has("character.217"), "the game's own menu closes the same way");
    t.s.menu = kNoMenu, t.s.moment = Moment::Scene, t.run();
    check(t.tap("menu").what == Order::Nothing, "and does not open in a scene");
    t.s.moment = Moment::Play, t.s.dark = t.s.covered = 1, t.run();
    check(!t.has("settings") && t.tap("settings").what == Order::Nothing, "nothing while the page is dark");
}

void maps() {
    Shown t;
    const auto tall = [&] {
        float most = 0;
        for (const Piece& p : t.all) if (p.kind == Piece::Field) most = std::max(most, p.h);
        return most;
    };
    const float small = tall();
    check(t.has("chapter") && small > 100 && small < 300 && t.page.map().find("he1_01 at he1_01") != std::string::npos, "the part's rooms below the room's map " + t.page.map());
    check(t.tap("chapter").sound == Order::Cursor && tall() > 1.5f * small, "a tap makes them the large map");
    t.tap("chapter");
    check(tall() == small, "and small again");
    strcpy(t.s.room, "wa1_05"), t.run(60);
    check(!t.has("chapter") && t.says("1") && t.says("25") && !t.says("26"), "the gates of Sammer's Kingdom are numbers");
    strcpy(t.s.room, "wa3_25"), t.run(60);
    check(t.says("51") && t.says("75") && !t.says("50"), "in each part its own");
    strcpy(t.s.room, "dan_21"), t.s.numbers[0] = 19, t.run(60);
    const auto chests = [&] { return std::ranges::count_if(t.all, [](const Piece& p) { return p.kind == Piece::Picture && p.y > 750 && p.y < 880; }); };
    check(t.says("<dungeon_001>  <dungeon_002> 20") && t.says("100") && chests() == 9, "the floor of the Pit, and the chests that are left");
    check(t.tap("filter." + std::to_string((int)art::Sign::Things)).what == Order::Filters && !chests() && t.tap("filter." + std::to_string((int)art::Sign::Things)).what == Order::Filters, "which can be switched off there, too");
    t.s.flags[434 / 32] |= 1u << 434 % 32, t.run();
    check(chests() == 8, "one less when it was opened");
    t.s.numbers[0] = 109, t.run();
    check(t.says("<dungeon_001>  <dungeon_002> 10") && chests() == 9, "the other Pit has its own");
}

void filters() {
    Shown t;
    t.run(3);
    const int things = (int)art::Sign::Things;
    check(t.has("filter." + std::to_string(things)) && !t.has("filter." + std::to_string((int)art::Sign::Shop)), "a filter for each kind that is there " + t.page.describe());
    const size_t all = t.all.size();
    const Order o = t.tap("filter." + std::to_string(things));
    check(o.what == Order::Filters && o.value == 1 << things && t.all.size() < all && t.has("filter." + std::to_string(things)), "one is switched off, and can be on again");
    t.page.choose({0, 0}), t.run();
    check(t.all.size() == all, "as it was kept");
    const auto hints = [&] { return t.run(3), t.all.size(); };
    const size_t usual = hints();
    t.page.choose({1, 0});
    check(hints() > usual, "from the middle step on it says where something is hidden");
}

void lists() {
    Shown t;
    check(t.has("cards") && !t.says("item 283"), "missing Catch Cards are a list that isn't open at first");
    t.tap("cards");
    const auto listed = [&] { return std::ranges::count_if(t.all, [&](const Piece& p) { return p.kind == Piece::Text && t.page.text(p.which).starts_with("item "); }); };
    const auto before = listed();
    check(before > 3 && t.has("close"), "it opens " + t.page.describe());
    memset(t.s.cards, 0xFF, sizeof t.s.cards), t.run();
    check(!listed() && !t.has("cards"), "with all of them there is none");
    t.tap("close");
    memset(t.s.cards, 0, sizeof t.s.cards), strcpy(t.s.room, "ls4_01"), t.s.story = 400, t.run(60), t.tap("cards");
    check(t.has("cards_page") && t.says("1 / 2  >") && listed() == 22 && t.tap("cards_page").sound && t.says("2 / 2  >") && listed() < 22, "a long one has pages");

    Shown n;
    n.tap("next"), n.run(3);
    const auto advice = [&] { return std::ranges::any_of(n.all, [&](const Piece& p) { return p.kind == Piece::Paragraph && n.page.text(p.which) == "Je vois une porte\u00E8 "; }); };
    check(advice(), "what to do next, in the language of the game " + n.page.describe());
    n.s.story = 420, n.tap("close"), n.run();
    check(!n.has("next"), "after the story there is no advice");
}

void bosses() {
    Shown t;
    t.s.bosses[0] = {453, 12, 20}, t.run(2);
    check(!t.says("12 / 20"), "the HP of a boss is an option");
    t.page.choose({0, 0, true}), t.run(2);
    check(t.says("12 / 20") && t.says("item 453"), "with its name");
    t.s.bosses[0] = {}, t.run(2);
    check(!t.says("item 453"), "and goes with it");
}

}  // namespace

void hud_page_tests() {
    shows();
    switches();
    items();
    fingers();
    maps();
    filters();
    lists();
    bosses();
}
