// SPDX-License-Identifier: MPL-2.0
// The level's page on the second screen: what is on it and what a touch does.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>

#include "hud/chapter.h"
#include "hud/page.h"
#include "system/mods.h"
#include "system_test.h"

namespace {

using namespace hud;

std::map<std::string, std::string, std::less<>> g_names;  // of places, for the next Shown

struct Shown {
    LevelPage page{{[] {
                        art::Signs signs;
                        for (art::Picture& p : signs) p.w = p.h = 8, p.pixels.assign(64, 0xFF0000FF);
                        return signs;
                    },
                    [](int) { return art::Picture{4, 4, std::vector<uint32_t>(16, ~0u)}; }, [names = g_names](std::string_view key) { const auto it = names.find(key); return it != names.end() ? it->second : key == "place_town_02" ? "Place" : "<" + std::string(key) + ">"; }, [](int item) { return "item " + std::to_string(item); },
                    [](int item) { return item; }, 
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
        return std::ranges::any_of(all, [&](const Piece& p) { return (p.kind == Piece::Text || p.kind == Piece::Paragraph) && page.text(p.which) == text; });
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
    strcpy(t.s.room, "mac_02"), t.s.place[2] = 1500, t.run(60);
    check(t.says("<place_town_02_out>") && !t.says("1-1"), "in the towns the name goes by where in the room the player is");
    strcpy(t.s.room, "mac_04"), t.all = t.page.show(t.plan, t.s, nullptr, 1240, 1080, 1 / 60.0f);
    check(t.says("<place_town_02_out>"), "and stays while the player goes to another room");

    g_names = {{"place_town_02", "Svoltadilà, 2º piano"}, {"place_town_03", "Svoltadilà, 3º piano"}, {"place_town_tw", "Torre di Svoltadilà"}};
    Shown italian;
    strcpy(italian.s.room, "mac_02"), italian.run(60);
    check(italian.says("Torre") && !italian.says("Torre di"), "a place without the name of its town, and without the small word before that");
    g_names["place_town_tw"] = "";
    Shown changed;
    strcpy(changed.s.room, "mac_02"), changed.run(60);
    check(changed.says("2º piano") && !changed.says("Torre"), "a place may have no name");
    g_names.clear();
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
    t.device.menu = true, t.run(60);
    check(t.tap("settings").what == Order::Nothing && t.tap("character.217").what == Order::Nothing && t.tap("menu").what == Order::Nothing && t.tap("items").sound == Order::Silent, "nothing under the cast while the app's menu is open");
    t.device.menu = false, t.run(60), t.s.moment = Moment::Menu, t.s.menu = kPlusMenu, t.run();
    check(t.tap("menu").what == Order::GameMenu && !t.has("character.217"), "the game's own menu closes the same way");
    t.s.menu = kNoMenu, t.s.moment = Moment::Scene, t.run();
    check(t.tap("menu").what == Order::Nothing, "and does not open in a scene");
    t.s.moment = Moment::Play, t.s.covered = 1, t.run();
    check(!t.has("settings") && t.tap("settings").what == Order::Nothing, "nothing while the page is dark");
}

void maps() {
    Shown t;
    const auto area = [&] {  // of the last one: the chapter's
        float one = 0;
        for (const Piece& p : t.all) if (p.kind == Piece::Field) one = p.w * p.h;
        return one;
    };
    const float usual = area();
    check(t.has("chapter") && t.page.map().find("he1_01!") != std::string::npos, "the part's rooms beside the room's map " + t.page.map());
    check(t.tap("room").sound == Order::Silent && area() == usual, "the room has no picture here, so nothing can be opened");
    strcpy(t.s.room, "wa1_05"), t.run(60);
    check(t.has("chapter") && t.says("1") && t.says("25") && !t.says("26"), "the gates of Sammer's Kingdom have their numbers");
    strcpy(t.s.room, "dan_21"), t.s.numbers[0] = 19, t.run(60);
    const auto chests = [&] { return std::ranges::count_if(t.all, [](const Piece& p) { return p.kind == Piece::Picture && p.y > 690 && p.y < 800; }); };
    check(t.says("<dungeon_001>  <dungeon_002> 20") && t.says("100") && chests() == 9, "the floor of the Pit, and the chests that are left");
    check(t.tap("filter." + std::to_string((int)art::Sign::Things)).what == Order::Filters && !chests() && t.tap("filter." + std::to_string((int)art::Sign::Things)).what == Order::Filters, "which can be switched off there, too");
    t.s.flags[434 / 32] |= 1u << 434 % 32, t.run();
    check(chests() == 8, "one less when it was opened");
    t.s.numbers[0] = 109, t.run(130);
    check(t.says("<dungeon_001>  <dungeon_002> 10") && chests() == 9, "the other Pit has its own");
}

Rect room_on(Shown& t, const char* name) {
    for (const Spoken& one : t.page.spoken()) if (one.id == 100000 + chapter_room(name)) return {one.x, one.y, one.w, one.h};
    return {};
}
Order touch_at(Shown& t, float x, float y, int times = 40) {
    t.page.touch(Finger::Down, x, y);
    const Order o = t.page.touch(Finger::Up, x, y);
    t.run(times);
    return o;
}
const Piece* label(const Shown& t) {
    const auto i = std::ranges::find_if(t.all, [](const Piece& p) { return p.kind == Piece::Label || p.kind == Piece::NamedLabel; });
    return i == t.all.end() ? nullptr : &*i;
}

void zooms() {
    Shown t;
    strcpy(t.s.room, "he1_01"), t.s.story = 20, t.run(60);
    struct Seen { Rect field, paper; };
    const auto map = [&] {
        const auto i = std::ranges::find(t.all, Piece::Field, &Piece::kind);
        return i == t.all.end() ? Seen{} : Seen{{i->x, i->y, i->w, i->h}, {i[1].x, i[1].y, i[1].w, i[1].h}};
    };
    const auto near = [](float a, float b) { return std::fabs(a - b) < 1.5f; };
    const Seen usual = map();
    float x = usual.field.x + 0.3f * usual.field.w, y = usual.field.y + 0.6f * usual.field.h;
    t.page.wheel(3, x, y), t.run();
    t.page.touch(Finger::Down, x, y), t.page.touch(Finger::Moves, x + 50, y, 2, 50), t.page.touch(Finger::Moves, x + 90, y, 2, 90), t.page.touch(Finger::Up, x, y), t.run(40);
    check(t.has("chapter") && !t.has("back") && near(map().paper.w, usual.paper.w) && near(map().paper.x, usual.paper.x), "the level's map neither moves nor grows, and a drag there is no tap");
    bool beside = false;
    for (float down = 5; down < usual.field.h && !beside; down += 10)
        for (float right = 5; right < usual.field.w && !beside; right += 10) {
            const float px = usual.field.x + right, py = usual.field.y + down;
            beside = std::ranges::none_of(t.page.spoken(), [&](const Spoken& one) { return one.id >= 100000 && px > one.x - 70 && px < one.x + one.w + 70 && py > one.y - 70 && py < one.y + one.h + 70; });
            if (beside) check(touch_at(t, px, py).sound == Order::Silent && t.has("chapter"), "nothing happens beside the rooms");
        }
    check(beside, "there is a place without a room");

    const Rect second = room_on(t, "he1_02");
    check(second.w > 0 && touch_at(t, second.x + second.w / 2, second.y + second.h / 2).sound == Order::Cursor && t.has("back") && !t.has("chapter"), "a tap on a room opens that one " + t.page.describe());
    check(t.page.map().starts_with("room") && map().field.h > 1.3f * usual.field.h, "as high as both maps were");
    const Seen large = map();
    x = large.field.x + 0.5f * large.field.w, y = large.field.y + 0.5f * large.field.h;
    t.page.wheel(2, x, y), t.run();
    Seen now = map();
    check(near(now.paper.w, 1.44f * large.paper.w), "a wheel enlarges it");
    t.page.touch(Finger::Down, x, y), t.page.touch(Finger::Moves, x - 40, y), t.page.touch(Finger::Moves, x - 60, y);
    check(!t.page.touch(Finger::Up, x - 60, y).sound && (t.run(), near(map().paper.w, now.paper.w) && map().paper.x < now.paper.x - 15) && t.has("back"), "a finger moves it, and that is no tap");
    now = map();
    t.page.touch(Finger::Down, x, y), t.page.touch(Finger::Moves, x, y, 2, 50), t.page.touch(Finger::Moves, x, y, 2, 75), t.page.touch(Finger::Moves, x, y, 1), t.page.touch(Finger::Up, x, y), t.run();
    check(near(map().paper.w, 1.5f * now.paper.w), "two fingers enlarge it");

    t.page.wheel(-30, x, y), t.run(20);
    std::set<int> said;
    Piece one{};
    for (float down = 30; down < large.field.h; down += 55)
        for (float right = 30; right < large.field.w; right += 55) {
            now = map();
            touch_at(t, large.field.x + right, large.field.y + down, 2);
            if (!label(t)) continue;
            one = *label(t), said.insert(one.which);
            check(t.has("back") && near(map().paper.w, now.paper.w) && near(map().paper.x, now.paper.x), "a tap leaves the map as it is");
            check(one.x >= large.field.x && one.y >= large.field.y && one.x + one.w <= large.field.right() && one.y + one.h <= large.field.bottom(), "the label is within the map");
        }
    check(!said.empty() && std::ranges::all_of(said, [](int w) { return w >= (int)Word::KeyHere && w < (int)Word::kWords; }), "signs say what they are: " + std::to_string(said.size()));
    t.run(130);
    check(!label(t), "for a moment");
    t.page.wheel(-30, x, y), t.run();
    check(map().paper.w <= large.paper.w + 1.5f && map().paper.w < map().field.w + 1.5f, "all of the room can be seen");
    check(t.tap("back").sound == Order::Cursor && (t.run(40), t.has("chapter")) && !t.has("back") && near(map().paper.w, usual.paper.w), "the arrow leads back to the level");
    const Rect first = room_on(t, "he1_02");
    touch_at(t, first.x + 5, first.y + 5), strcpy(t.s.room, "he2_01"), t.run(60);
    check(t.has("back") && t.page.map().find("he1_02!") == std::string::npos, "in another level it shows the player's room");
    t.tap("back"), t.run(40);
    check(t.has("chapter") && room_on(t, "he2_01").w > 0, "and that level");
    t.s.story = 0, strcpy(t.s.room, "he1_01"), t.run(60);
    check(room_on(t, "he1_06").w == 0, "a room that isn't found yet is not there to be opened");
}

void filters() {
    Shown t;
    t.run(3);
    const int things = (int)art::Sign::Things;
    check(t.has("filter." + std::to_string(things)) && !t.has("filter." + std::to_string((int)art::Sign::Shop)), "a filter for each kind that is there " + t.page.describe());
    const size_t all = t.all.size();
    const Order o = t.tap("filter." + std::to_string(things));
    const auto says = [&](Word which, Word how) { return std::ranges::any_of(t.all, [&](const Piece& p) { return p.kind == Piece::Words && p.which == ((int)which | (int)how << 8); }); };
    check(o.what == Order::Filters && o.value == 1 << things && t.has("filter." + std::to_string(things)) && says(Word::Things, Word::Hidden) && !t.says("1-1"), "one is switched off, can be on again, and it says what that was");
    const auto read = [&] { return std::ranges::any_of(t.page.spoken(), [&](const Spoken& p) { return p.word == Word::Things && p.taps && !p.state; }); };
    check(read(), "aloud, too");
    t.run(130);
    check(t.all.size() < all && !says(Word::Things, Word::Hidden) && t.says("1-1"), "for a moment");
    t.page.choose({0, 0}), t.run(2);  // the signs of the level's map get their places on its own thread
    check(t.all.size() == all, "as it was kept");
    const auto hints = [&] { return t.run(3), t.all.size(); };
    strcpy(t.s.room, "he2_01"), t.run(60);
    const size_t there = hints();
    t.page.choose({1, 0});
    check(hints() > there, "from the middle step on it says where something is hidden");
}

void lists() {
    Shown t;
    check(t.has("cards") && !t.says("item 283"), "missing Catch Cards are a list that isn't open at first");
    t.tap("cards");
    const auto listed = [&] { return std::ranges::count_if(t.all, [&](const Piece& p) { return p.kind == Piece::Paragraph && t.page.text(p.which).starts_with("item "); }); };
    const auto before = listed();
    check(before > 3 && t.has("close"), "it opens " + t.page.describe());
    memset(t.s.cards, 0xFF, sizeof t.s.cards), t.run();
    check(!listed() && !t.has("cards"), "with all of them there is none");
    t.tap("close");
    memset(t.s.cards, 0, sizeof t.s.cards), strcpy(t.s.room, "ls4_01"), t.s.story = 400, t.run(60), t.tap("cards");
    check(t.has("cards_page") && t.says("1 / 3  >") && listed() == 13 && t.tap("cards_page").sound && t.says("2 / 3  >") && listed() == 13, "a long one has pages");

    // the page is made anew when the disc is back, and who draws it keeps the texts of the one before
    std::map<int, std::string> kept;
    for (const int hp : {7, 25}) {
        Shown one;
        one.s.shown_hp = (decltype(one.s.shown_hp))hp, one.s.shown_most_hp = 30, one.run(3);
        bool same = true;
        for (const Piece& p : one.all)
            if (p.kind == Piece::Text || p.kind == Piece::Paragraph) same &= kept.try_emplace(p.which, one.page.text(p.which)).first->second == one.page.text(p.which);
        check(same, "a new page does not use the numbers of the texts of another one");
    }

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
    t.run(60);
    // The maps change their size beside the bars: what is seen of them never vanishes at once.
    const auto seen = [&] {
        float veil = 0;
        bool map = false;
        for (const Piece& p : t.all) map |= p.kind == Piece::Field, veil = p.kind == Piece::Plate && map && p.w > 1000 && p.h > 300 ? std::max(veil, p.alpha) : veil;
        return map ? 1 - veil : 0;
    };
    float before = seen(), most = 0;
    check(before == 1, "a map is there");
    for (const int hp : {12, 0}) {
        t.s.bosses[0] = {hp ? 453 : 0, hp, 20};
        for (int i = 0; i < 90; i++, before = seen()) {
            t.plan = next(t.plan, t.device, t.s, 1 / 60.0f), t.all = t.page.show(t.plan, t.s, nullptr, 1240, 1080, 1 / 60.0f);
            most = std::max(most, before - seen());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(before == 1, "and there again");
    }
    check(most < 0.2f, "the maps go slowly, not at once: " + std::to_string(most));
    const auto where = [&] {
        std::vector<std::pair<int, int>> all;
        for (const Piece& p : t.all) if (p.kind == Piece::Field) all.push_back({(int)p.w, (int)p.h});
        return all;
    };
    strcpy(t.s.room, "he3_02"), t.s.story = 33, t.run(90), before = seen(), most = 0;
    const auto lay = where();  // the level's map; no room has a file here
    t.s.story = 34;
    for (int i = 0; i < 90; i++, before = seen()) {
        t.plan = next(t.plan, t.device, t.s, 1 / 60.0f), t.all = t.page.show(t.plan, t.s, nullptr, 1240, 1080, 1 / 60.0f);
        most = std::max(most, before - seen());
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    check(lay.size() == 1 && where().size() == 1 && lay == where() && before == 1 && most < 0.2f, "nor do they when a door opens: " + std::to_string(most));
    strcpy(t.s.room, "bos_01"), t.run(30);
    check(t.page.there(), "a room without a map waits for none");
}

// ---- is it large enough to read and to touch?

struct Display { const char* name; float w, h, ppi; };
constexpr Display kDisplays[] = {{"AYN Thor", 1240, 1080, 420}, {"below the game on an unfolded phone", 2184, 740, 368}, {"on a wider one", 2208, 736, 380}, {"on a tall one", 2268, 1164, 426}, {"on a tablet", 1600, 1660, 274},
                                 {"phone", 1080, 2400, 400}, {"phone on its side", 2400, 1080, 400}, {"small phone", 720, 1600, 270}, {"two screens side by side", 1350, 1800, 401}};
constexpr float kFinger = 7, kLetter = 2.4f, kMapLetter = 1.2f;  // mm; the second one is the em, capitals have 0.74 of it
constexpr const char* kWords[] = {"hp", "score", "coins", "pixls", "items", "game_menu", "settings", "tap_again", "close", "what_next", "people", "shops", "things", "save", "places", "cards", "shown", "hidden", "room_map", "level_map", "guide", "key_here", "key_letter", "key_story", "key_pale", "key_lands", "key_half", "key_things", "key_places", "key_cards", "key_counts", "hand_move", "hand_zoom", "hand_map", "hand_mario", "hand_letter", "hand_row", "hand_back", "hand_guide", "mark_chest", "mark_item", "mark_card", "mark_treasure", "mark_save", "mark_heal", "mark_shop", "mark_inn", "mark_fortune", "mark_card_shop", "mark_cook", "mark_bar", "mark_person", "mark_lock", "mark_star", "mark_pillar", "mark_boss", "mark_joins", "mark_task", "mark_secret", "mark_chapter", "mark_way", "mark_use"};
static_assert(std::size(kWords) == (size_t)Word::kWords);

// How wide letters are, in hundredths of an em: those of the game, for what it hasn't those of a bold font.
float wide(const std::string& s) {
    static const std::pair<const char*, int> kLetters[] = {{" \u00A0\u202F", 44}, {"0ACDEFGHKOPRTUVXYadÀÁÂÃÄÇÉ", 79}, {"MNW%mw", 95}, {"1r-", 48}, {"Il:.,'!i’¡", 24}, {"fjíìï()/", 43}, {"gzstx", 60}};
    static const std::map<std::string, int> known = [] {
        std::map<std::string, int> all;
        for (const auto& [letters, is] : kLetters)
            for (const char* c = letters; *c;) {
                const size_t n = (uint8_t)*c < 0x80 ? 1 : (uint8_t)*c < 0xE0 ? 2 : 3;
                all[std::string(c, n)] = is, c += n;
            }
        return all;
    }();
    float sum = 0;
    for (size_t i = 0; i < s.size();) {
        const size_t n = (uint8_t)s[i] < 0x80 ? 1 : (uint8_t)s[i] < 0xE0 ? 2 : 3;
        const std::string one = s.substr(i, n);
        const auto k = known.find(one);
        const bool russian = n == 2 && (uint8_t)s[i] >= 0xD0;
        sum += k != known.end() ? (float)k->second / 100 : n == 3 ? 1 : !russian ? 0.72f : std::string("ЖМШЩЮФжмшщыю").find(one) != std::string::npos ? 0.88f : 0.64f;
        i += n;
    }
    return sum;
}

// So large it is drawn (LevelPage.java)
float drawn(const std::string& s, const Piece& p) {
    if (p.count < 2) return std::min(p.size, p.w / wide(s));
    for (float size = p.size;; size *= 0.95f) {
        int lines = 1;
        float x = 0, longest = 0;
        std::istringstream all(s);
        for (std::string one; all >> one;) {
            const float w = wide(one) * size;
            longest = std::max(longest, w);
            if (x > 0 && x + 0.44f * size + w > p.w) lines++, x = 0;
            x += (x > 0 ? 0.44f * size : 0) + w;
        }
        if ((uint8_t)s[0] >= 0xE0) lines = (int)std::ceil(longest / p.w), longest = 0;  // in Japanese a line may end anywhere
        if ((longest <= p.w && (float)lines * 1.2f * size <= p.h) || size < 1) return size;
    }
}

void sizes() {
    std::map<std::string, std::map<std::string, std::string>> languages;
    for (const std::string l : {"", "-de", "-es", "-fr", "-it", "-ja", "-nl", "-pt", "-ru"}) {
        std::ifstream file(std::string(SUPERPAPERFLIP_SOURCE "/android/app/src/main/res/values") + l + "/strings.xml");
        for (std::string line; std::getline(file, line);) {
            const size_t name = line.find("name=\"page_"), from = line.find('>', name), to = line.find("</", from);
            if (name != line.npos && to != line.npos) languages[l][line.substr(name + 11, line.find('"', name + 11) - name - 11)] = line.substr(from + 1, to - from - 1);
        }
        for (const char* w : kWords) check(!languages[l][w].empty(), std::string("a word for ") + w + " in" + l);
    }
    for (const Display& d : kDisplays) {
        Shown t;
        std::set<int> seen;
        std::set<std::string> small;
        const float mm = d.ppi / 25.4f;
        const auto look = [&](const char* when) {
            t.run(20, d.w, d.h);
            for (const Spoken& b : t.page.spoken()) {
                if (b.taps && b.id < 100000 && std::min(b.w, b.h) < kFinger * mm) small.insert(std::string(when) + " button " + std::to_string(b.id) + " " + std::to_string(b.w / mm) + " x " + std::to_string(b.h / mm));
                if (b.x < -0.5f || b.y < -0.5f || b.x + b.w > d.w + 0.5f || b.y + b.h > d.h + 0.5f) small.insert(std::string(when) + " outside " + std::to_string(b.id));
            }
            const Piece* last = nullptr;
            for (const Piece& p : t.all) {
                const bool label = last && last->kind == Piece::Plate && p.y == last->y && p.h == last->h;  // the number of a room on a map
                last = &p;
                if (p.kind == Piece::Text && t.page.text(p.which).find_first_not_of("0123456789 /->") == std::string::npos && drawn(t.page.text(p.which), p) < (label ? kMapLetter : kLetter) * mm) small.insert(std::string(when) + " " + t.page.text(p.which) + " " + std::to_string(drawn(t.page.text(p.which), p) / mm));
                if (p.kind != Piece::Words) continue;
                seen.insert(p.which & 255), seen.insert(p.which >> 8);
                for (auto& [l, words] : languages) {
                    const std::string s = words[kWords[p.which & 255]] + (p.which >> 8 ? ": " + words[kWords[p.which >> 8]] : "");
                    if (const float is = drawn(s, p); is < kLetter * mm) small.insert(std::string(when) + " " + s + " " + std::to_string(is / mm));
                }
            }
        };
        const auto tap = [&](const std::string& button) {
            float x = -1, y = -1;
            t.page.find(button, x, y), t.page.touch(Finger::Down, x, y), t.page.touch(Finger::Up, x, y);
        };
        t.s.characters = 15, t.s.pixls = 0xFFF, t.s.pixl = 221, t.s.story = 15;
        t.s.shown_hp = t.s.shown_most_hp = 100, t.s.shown_score = 9999999, t.s.next_score = 9999999, t.s.shown_coins = 999;
        t.run(60, d.w, d.h), look("page");
        check(t.has("next") && t.has("pixls") && t.has("character.219") && t.has("cards"), std::string("all there is, on ") + d.name);
        for (const char* list : {"pixls", "items", "cards", "next"}) {
            tap(list), look(list);
            check(t.has("close"), std::string(list) + " open");
            if (!strcmp(list, "cards") && &d == kDisplays)
                for (const Piece& p : t.all)
                    for (const char* name : {"Miauberraschung", "Parabruyinsecte", "Knochentrocken", "Tetraparatroopa"})
                        if (p.kind == Piece::Paragraph && drawn(name, p) < 0.62f * p.size) small.insert(std::string("a card's name would be broken: ") + name);
            if (!strcmp(list, "items")) tap("item.1"), look("marked");
            tap("close"), t.run(20, d.w, d.h);
        }
        t.s.story = 20, t.run(40, d.w, d.h);
        const Rect room = room_on(t, "he1_02");
        const float room_x = room.x + room.w / 2, room_y = room.y + room.h / 2;
        t.page.touch(Finger::Down, room_x, room_y), t.page.touch(Finger::Up, room_x, room_y), t.run(40, d.w, d.h);
        check(room.w > 0 && t.has("back"), std::string("a room opens on ") + d.name), look("a room");
        tap("back"), t.run(40, d.w, d.h), check(t.has("chapter") && !t.has("back"), "and closes");
        t.s.story = 15, t.run(40, d.w, d.h);
        t.page.choose({2, 0, true}), t.s.bosses[0] = t.s.bosses[1] = t.s.bosses[2] = {453, 200, 200}, look("bosses");
        t.s.bosses[0] = t.s.bosses[1] = t.s.bosses[2] = {};
        for (const art::Sign one : {art::Sign::Shop, art::Sign::People, art::Sign::Places, art::Sign::Things, art::Sign::Save})
            for (const char* room : {"he1_01", "mac_02", "wa1_05", "dan_21", "ls4_01", "he2_01", "he1_02"}) {
                strcpy(t.s.room, room), t.run(40, d.w, d.h);
                if (!t.has("filter." + std::to_string((int)one))) continue;
                for (int i = 0; i < 2; i++) tap("filter." + std::to_string((int)one)), look(room);
                break;
            }
        strcpy(t.s.room, "dan_21"), t.run(40, d.w, d.h), look("the Pit");
        for (const char* name : {"dan_21", "he1_01"}) {
            strcpy(t.s.room, name), t.run(40, d.w, d.h);
            tap("guide"), look("the signs"), tap("guide");
            t.page.hand(true, {"L", "R ZL ZR", "A", "Y", "< >", "^ v", "B", "X"}), look("with buttons");
            for (int i = 0; i < 3; i++) t.page.steer({}, 0.02f), t.page.steer({Hands::Guide}, 0.02f), look(i ? "the buttons" : "the signs, with buttons");
            t.page.hand(false);
        }
        std::string all;
        for (const std::string& one : small) all += "\n  " + one;
        check(small.empty(), std::string("everything can be read and touched on ") + d.name + all);
        for (int i = 0; i < (int)Word::kWords; i++) if (i != (int)Word::Guide && i != (int)Word::Cards && i != (int)Word::RoomMap && i != (int)Word::LevelMap && i != (int)Word::Hidden && i != (int)Word::Shown && i < (int)Word::MarkChest) check(seen.contains(i), std::string("seen ") + kWords[i]);
    }
}

Order presses(Shown& t, uint32_t key) {
    t.page.steer({}, 1 / 60.0f);
    const Order o = t.page.steer({key}, 1 / 60.0f);
    t.page.steer({}, 1 / 60.0f);
    t.run(20);
    return o;
}
std::string lit_button(const Shown& t) {
    const Piece* best = nullptr;
    for (const Piece& p : t.all) if (p.kind == Piece::Plate && p.colour == 0xFFC83C) best = &p;
    if (!best) return "";
    const float x = best->x + best->w / 2, y = best->y + best->h / 2;
    for (const std::string& name : {"room", "chapter", "back", "pixls", "items", "next", "menu", "settings", "close", "cards", "character.216", "character.217", "filter.1", "filter.2", "filter.3", "filter.4", "filter.5", "item.1", "item.4", "pixl.221", "pixl.222"}) {
        float at_x = 0, at_y = 0;
        if (t.page.find(name, at_x, at_y) && std::fabs(at_x - x) < 2 && std::fabs(at_y - y) < 2) return name;
    }
    return "another";
}

void hands() {
    Shown t;
    t.s.characters = 3, t.s.pixls = 7, t.run(60);
    check(!t.has("leave") && t.has("guide") && presses(t, Hands::Accept).sound == Order::Silent, "the page hears no buttons before it is given them");
    t.page.hand(true, {"L", "R", "A", "Y", "< >", "^ v", "B", "X"}), t.page.steer({Hands::Back}, 1 / 60.0f), t.run(60);
    check(t.has("leave") && t.says("B") && lit_button(t) == "chapter", "then it says how they are given back, and which map they move " + lit_button(t));
    check(t.page.steer({Hands::Back}, 1 / 60.0f).what == Order::Nothing, "what is still held from before does nothing");
    check(presses(t, Hands::Right).sound == Order::Cursor && presses(t, Hands::Accept).sound == Order::Cursor && (t.run(60), t.has("back")) && t.page.map().starts_with("room"), "right picks the next room, and A opens it " + t.page.describe());
    check(presses(t, Hands::Accept).sound == Order::Cursor && (t.run(60), t.has("chapter")) && !t.has("back"), "A leads back to the level");
    presses(t, Hands::Mario);
    presses(t, Hands::Down);
    const std::string filter = lit_button(t);
    check(filter.starts_with("filter."), "down leads to the filters " + filter);
    Order o = presses(t, Hands::Accept);
    check(o.what == Order::Filters && o.value == 1 << (filter.back() - '0'), "and one is switched");
    presses(t, Hands::Accept), presses(t, Hands::Down);
    const std::string key = lit_button(t);
    check(key == "pixls" || key == "items" || key == "next" || key == "menu" || key == "settings", "below them is the row of buttons " + key);
    for (int i = 0; i < 6; i++) presses(t, Hands::Left);
    check(lit_button(t) == "pixls", "which ends at the left " + lit_button(t));
    presses(t, Hands::Right);
    check(lit_button(t) == "items", "the items are the next one");
    presses(t, Hands::Accept);
    check(t.has("item.1") && lit_button(t) == "item.1", "their list opens with the first one chosen " + lit_button(t));
    t.page.steer({0, 1, 0, 0}, 1 / 60.0f), t.page.steer({}, 1 / 60.0f), t.run(2);
    check(lit_button(t) == "item.4", "the stick moves there, too " + lit_button(t));
    presses(t, Hands::Accept), o = presses(t, Hands::Accept);
    check(o.what == Order::Switch && o.value == (81 | mods::kAloud), "an item is used with two presses");
    check(lit_button(t) == "items", "and the row has the frame again " + lit_button(t));
    for (int i = 0; i < 6; i++) presses(t, Hands::Right);
    check(lit_button(t) == "settings" && presses(t, Hands::Accept).what == Order::OwnMenu, "the app's menu");
    presses(t, Hands::Left);
    check(presses(t, Hands::Accept).what == Order::GameMenu, "the game's menu");
    check(presses(t, Hands::Back).what == Order::Nothing && lit_button(t) == "chapter" && presses(t, Hands::Back).what == Order::Leave, "back leads to the map and then out of it");
    check(t.tap("leave").what == Order::Leave && t.has("settings"), "a finger can do that, too");
    presses(t, Hands::Guide);
    const auto lines = [&] { return std::ranges::count_if(t.all, [](const Piece& p) { return p.kind == Piece::Words && p.which >= (int)Word::KeyHere && p.which < (int)Word::kWords; }); };
    check(lines() == 10, "ten lines about the signs");
    presses(t, Hands::Guide);
    check(lines() == 8, "then those about the buttons");
    presses(t, Hands::Guide);
    check(!lines(), "and the map again");
    presses(t, Hands::Down), presses(t, Hands::Down);
    for (int i = 0; i < 6; i++) presses(t, Hands::Left);
    for (int i = 0; i < 90; i++) t.page.steer({Hands::Right}, 1 / 60.0f), t.run();
    check(lit_button(t) == "settings", "a held button goes on along the row " + lit_button(t));
    t.device.dark = true, t.run(60);
    check(t.page.steer({}, 0.1f).what == Order::Nothing && t.page.steer({Hands::Back}, 0.1f).what == Order::Leave, "it can be left while nothing is shown");
    t.device.dark = false, t.page.steer({}, 0.1f), t.page.hand(false), t.run(60);
    check(!t.has("leave") && lit_button(t).empty(), "nothing of it stays when the buttons are given back");
    t.tap("guide");
    check(lines() == 10, "a finger opens the page about the signs");
    t.tap("guide");
    check(!lines() && !t.has("close"), "and closes it: there are no buttons to speak of");
}

void counts() {
    Shown t;
    const auto things = [&] {
        int of[2] = {};
        float x = 0, y = 0;
        t.page.find("filter." + std::to_string((int)art::Sign::Things), x, y);
        for (const Piece& p : t.all)
            if (p.kind == Piece::Text && x > p.x && x < p.x + p.w && std::fabs(p.y + p.h / 2 - y) < 60) sscanf(t.page.text(p.which).c_str(), "%d/%d", &of[0], &of[1]);
        return std::pair(of[0], of[1]);
    };
    const auto before = things();
    check(before.first == 0 && before.second > 0, "nothing is found at the start");
    t.s.flags[603 / 32] |= 1u << 603 % 32, t.s.flags[611 / 32] |= 1u << 611 % 32, t.run(2);
    check(things().second == before.second && things().first >= 1, "what the game has as found counts, and all stay all");
}

}  // namespace

void hud_page_tests() {
    sizes();
    shows();
    switches();
    items();
    fingers();
    maps();
    zooms();
    filters();
    lists();
    bosses();
    hands();
    counts();
}
