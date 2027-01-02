// SPDX-License-Identifier: MPL-2.0
// The rooms of a part of the story, the ways between them and what is still there, by the save flags.
#include <algorithm>
#include <cstring>

#include "hud/chapter.h"
#include "hud/page.h"
#include "system_test.h"

namespace {

using namespace hud;
#include "hud/chapters.inc"

State at(const char* room, int story) {
    State s{};
    s.steps = 1, s.sequence = kGame, s.stage = 2, s.story = story, strcpy(s.room, room);
    return s;
}
void set(State& s, uint32_t flag) { s.flags[flag / 32] |= 1u << flag % 32; }

void known() {
    check(chapter_room("he1_01") >= 0 && chapter_room("mac_02") >= 0 && chapter_room("tst_01") < 0 && chapter_room("sp4_09") < 0 && chapter_room("mac_22") < 0, "the rooms of the story, without what is not in use");
    check(chapter_page(chapter_room("he1_04")).size() == 6 && chapter_page(chapter_room("mac_12")).size() > 10 && chapter_page(chapter_room("mac_02")).size() > 10, "each part has a page, and each town");
    check(chapter_page(chapter_room("wa1_05")).size() > 25 && chapter_page(chapter_room("dan_21")).empty() && chapter_page(-1).empty(), "not where all rooms are alike");
    const auto open = [](const char* room, int story) { return chapter_open(chapter_room(room), at(room, story), 0).size(); };
    check(open("wa1_27", 283) == 1, "the World of Nothing shows none of the kingdom that was there");
    check(open("he1_01", 12) == 2 && open("he1_01", 14) == 3 && open("he1_01", 16) == 6, "Bestovius' house comes with the story, and then what lies behind the door that only a flip reaches");
    check(open("he4_01", 40) < open("he4_01", 60) && open("he4_01", 421) == chapter_page(chapter_room("he4_01")).size(), "so do the rooms behind locked doors");
    const float street[3] = {350, 0, -300}, tower[3] = {-375, 1500, -150}, outside[3] = {0, 0, 1500};
    const int a = chapter_room("mac_02", street), b = chapter_room("mac_02", tower), c = chapter_room("mac_02", outside);
    check(a != b && b != c && a != c && !strcmp(chapter_room_name(b), "mac_02"), "the street, the tower and the outskirts are three places of one room");
    check(chapter_floor("mac_02", "mac_01") == 1 && chapter_floor("mac_02", "mac_09") == -1 && chapter_floor("mac_09", "mac_02") == 1 && chapter_floor("mac_02", "he1_01") == 0, "up is up");
    const auto label = [](const State& s, const char* room, const float (&place)[3], const char* to) { return chapter_way(s, 0, room, place, to).text; };
    const State late = at("mac_02", 421);
    check(label(late, "mac_02", tower, "ta1_01") == "3" && label(late, "mac_02", street, "mac_09") == "place_town_01" && label(late, "mac_06", street, "mac_02") == "place_town_02_out" && label(late, "he1_01", street, "he1_02") == kRooms[chapter_room("he1_02")].number, "what is written at a way: " + label(late, "mac_02", tower, "ta1_01") + " " + label(late, "mac_02", street, "mac_09") + " " + label(late, "mac_06", street, "mac_02") + " " + label(late, "he1_01", street, "he1_02"));
    check(!chapter_way(at("mac_02", 8), 0, "mac_02", tower, "he1_01").shown && chapter_way(at("mac_02", 20), 0, "mac_02", tower, "he1_01").shown && !chapter_way(at("mac_02", 20), 0, "mac_02", tower, "mi1_01").shown, "the door to a chapter is there once its Pure Heart is");
    const float gate[3] = {0, 0, 95};
    check(!chapter_way(at("mac_02", 63), 0, "mac_02", gate, "place_town_02_out").shown && chapter_way(at("mac_02", 64), 0, "mac_02", gate, "place_town_02_out").shown, "the gate to the outskirts opens with the story");
    const float guard[3] = {0, 0, 0};
    check(label(at("wa2_03", 276), "wa2_03", guard, "wa2_02") == "26" && label(at("wa2_03", 421), "wa2_03", guard, "wa2_02") == "27", "the gates have the numbers that their guards say");
    check(chapter_person("mac_02", "dearu", at("mac_02", 20)) && !chapter_person("mac_02", "dearu", at("mac_02", 177)) && !chapter_person("mac_02", "man", at("mac_02", 20)) && !chapter_person("mac_01", "dodon", at("mac_01", 421)), "who is looked for");
    check(chapter_title("mac_02", tower) == "place_town_tw" && chapter_title("mac_02", street) == "place_town_02" && chapter_title("wa1_05", street).empty() && chapter_title("he1_01", street).empty(), "the title and the map call a place the same");
}

// A hidden way is on no map before it is found, and then on both.
void hidden() {
    const float pipe[3] = {260, 30, 0}, in[3] = {0, 0, 0};
    const auto seen = [](const State& s, const char* room) { return std::ranges::binary_search(chapter_open(chapter_room(s.room), s, 0), chapter_room(room)); };
    const auto shown = [&](const State& s) { return chapter_way(s, 0, "he2_03", pipe, "he2_06").shown; };
    State s = at("he2_03", 20);
    check(!shown(s) && !seen(s, "he2_06") && chapter_way(s, kSpoilers - 1, "he2_03", pipe, "he2_06").shown, "nobody hears of a hidden way before it is found, but who wants to");
    State behind = at("he2_06", 20);
    check(shown(behind) && seen(behind, "he2_06"), "who stands behind it has found it");
    s.found |= chapter_found(s, behind);
    check(s.found && shown(s) && seen(s, "he2_06"), "and it stays when they come back");
    check(shown(at("he2_03", 24)), "so it does once nobody can have come so far without it");
    check(!chapter_found(at("he2_03", 20), at("he2_04", 20)) && !chapter_found(at("he2_03", 20), at("he2_03", 20)), "a door that everybody sees is no find");
    for (const char* room : {"he2_06", "mi2_03", "ta4_02", "ta3_06", "sp4_04", "sp4_07", "ta4_12"}) {
        const State last = at(room, 421);
        const std::vector<int> open = chapter_open(chapter_room(room), last, 0);
        check(std::ranges::any_of(kLinks, [&](const ChapterLink& l) { return l.b >= 0 && l.what & ChapterLink::Secret && (!strcmp(kRooms[l.a].name, room) || !strcmp(kRooms[l.b].name, room)) && l.found >= 0 && std::ranges::binary_search(open, (int)l.a) && std::ranges::binary_search(open, (int)l.b); }), std::string("the main way to ") + room + " is there at the end");
    }
    const float dungeon[3] = {0, 0, 0};
    check(chapter_way(at("ta4_12", 122), 0, "ta4_12", dungeon, "ta4_03").shown && !chapter_way(at("ta4_03", 122), 0, "ta4_03", dungeon, "ta4_12").shown, "a pipe that is hidden on one side only shows on the other");
    check(!chapter_way(at("ta4_12", 122), 0, "ta4_12", dungeon, "ta4_15").shown, "no way to a room that is not on the map yet");
    for (const ChapterLink& l : kLinks) check(l.found < 0 || l.what & ChapterLink::Secret, "only hidden ways have to be found");
    check(!seen(at("ls2_01", 371), "ls2_03") && seen(at("ls2_01", 373), "ls2_03") && !seen(at("ls4_11", 410), "ls4_12"), "a trap and the end of the story are not told before");
}

// The tables of the pages: a line begins at its door and runs over no room, and where there is none the numbers say where the door leads.
void ways() {
    for (const ChapterRoom& r : kRooms) check(r.page < 0 || r.number[0] || r.title[0], std::string(r.name) + " has a number or a name");
    for (const ChapterLink& w : kLinks) {
        const ChapterRoom& a = kRooms[w.a];
        const std::string name = std::string(a.name) + " to " + (w.b < 0 ? w.out : kRooms[w.b].name);
        if (w.b < 0) continue;
        if (w.a == w.b) {
            check(w.out[0] >= 'a' && w.out[0] <= 'z' && !w.out[1], name + ": both ends have the same letter");
            continue;
        }
        const ChapterRoom& b = kRooms[w.b];
        check((a.number[0] || a.title[0]) && (b.number[0] || b.title[0]), name + ": both are marked");
    }
}

void marks() {
    const auto things = [](const char* room, const State& s, int spoilers = 0) { return chapter_counts(chapter_room(room), s, spoilers)[(size_t)art::Sign::Things]; };
    State s = at("he1_02", 12);
    const int before = things("he1_01", s);
    check(before > 0 && !chapter_counts(chapter_room("he1_01"), s, 0)[0], "things of a room where the player is not");
    set(s, 611);
    check(things("he1_01", s) == before - 1, "one less once its flag is set");
    s = at("he2_03", 25);
    check(chapter_counts(chapter_room("he2_03"), s, 0)[(size_t)art::Sign::Shop] == 1 && chapter_counts(chapter_room("he2_03"), s, 0)[(size_t)art::Sign::People] == 1, "shops always, people while the story needs them");
    s.story = 40;
    check(!chapter_counts(chapter_room("he2_03"), s, 0)[(size_t)art::Sign::People], "and then no longer");
    int least = 0, more = 0, all = 0, hidden = 0;
    s = at("he1_01", 421);
    for (int room = 0; chapter_room("he1_01") + room < 400; room++)
        for (int k = 1; k < art::kFirstHead; k++) least += chapter_counts(room, s, 0)[(size_t)k], more += chapter_counts(room, s, 1)[(size_t)k], all += chapter_counts(room, s, 2)[(size_t)k];
    for (int room = 0; room < 400; room++) hidden += chapter_hides(room, s, 0), check(!chapter_hides(room, s, 2), "the last step hides nothing");
    check(least < more && more < all && hidden, "each step for spoilers tells more " + std::to_string(least) + " " + std::to_string(more) + " " + std::to_string(all));
}

// Every page as the player has it at the end of the story, small and large: all of it on the field, nothing on top of each other, no name over a sign.
void names() {
    // A name out of the middle of a message: by letters, not by bytes, over a line's end
    std::map<std::string, std::string, std::less<>> found;
    const auto cut = [&](std::string_view message, const std::string& text) { found.clear(), chapter_names(ChapterRoomName::French, message, [&] { return text; }, found); };
    std::string text;
    for (int i = 0; i < 110; i++) text += "\u00e9";
    const std::string after = "vxpbe\nd'\u00e9ey3n, voil\u00e0";  // the name is no word, but has the sum of the disc's
    cut("fortune_teller_007", text + after);
    check(found.size() == 1 && found["room_he2_03"] == "Vxpbe d'\u00e9ey3n", "the name of a room is cut out of its message");
    cut("fortune_teller_007", "Et " + text + after);
    check(found.empty(), "a message with other words before the name has none");
    cut("fortune_teller_007", "court");
    check(found.empty(), "a message that is too short has none");
    cut("fortune_teller_999", text);
    check(found.empty(), "nor has any other");
}

}  // namespace

void hud_chapter_tests() {
    known();
    hidden();
    ways();
    marks();
    names();
}
