// SPDX-License-Identifier: MPL-2.0
// The rooms of a part of the story, the ways between them and what is still there, by the save flags.
#include <algorithm>
#include <cstring>

#include "hud/chapter.h"
#include "system_test.h"

namespace {

using namespace hud;

State at(const char* room, int story) {
    State s{};
    s.steps = 1, s.sequence = kGame, s.stage = 2, s.story = story, strcpy(s.room, room);
    return s;
}
void set(State& s, uint32_t flag) { s.flags[flag / 32] |= 1u << flag % 32; }

void known() {
    check(chapter_room("he1_01") >= 0 && chapter_room("mac_02") >= 0 && chapter_room("tst_01") < 0 && chapter_room("sp4_09") < 0, "the rooms of the story, without what is not in use");
    check(chapter_page(chapter_room("he1_04")).size() == 6 && chapter_page(chapter_room("mac_12")).size() == 7 && chapter_page(chapter_room("mac_02")).size() == 9, "each part has a page, and each town");
    check(chapter_page(chapter_room("wa1_05")).empty() && chapter_page(chapter_room("dan_21")).empty() && chapter_page(-1).empty(), "not where all rooms are alike");
    const auto open = [](const char* room, int story) { return chapter_open(chapter_room(room), at(room, story)).size(); };
    check(open("he1_01", 12) == 5 && open("he1_01", 14) == 6, "Bestovius' house comes with the story");
    check(open("he4_01", 40) < open("he4_01", 60) && open("he4_01", 421) == 12, "so do the rooms behind locked doors");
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

void picture() {
    int asked = 0;
    ChapterMap map([&](const std::string&, std::vector<uint8_t>&) { return asked++, false; }, [](art::Sign) { return Image::straight(4, 4, std::vector<uint8_t>(64, 255)); });
    const Tones tones{0x4A7AD6, 0xBED4FA, 0x1E3C8C};
    State s = at("he1_02", 12);
    std::vector<Sprite> all;
    const auto show = [&](float h = 200, uint32_t signs = ~0u) {
        for (int i = 0; i < 2; i++) all = map.show(s.room, s, tones, 1192, h, 1, 0, signs), map.finish();
        return all.size();
    };
    show();
    check(all.size() > 3 && all[0].w == 1192 && map.describe().starts_with("he1_01 at he1_02 rooms 5 of 6"), "the picture, signs and the player " + map.describe());
    const auto in = [](const Sprite& p, float h) { return p.x >= -1 && p.y >= -1 && p.x + p.w <= 1193 && p.y + p.h <= h + 1; };
    check(std::ranges::all_of(all, [&](const Sprite& p) { return in(p, 200); }), "all of it inside");
    const int first = asked;
    const size_t with = all.size();
    check(first == 5, "each room is read once");
    strcpy(s.room, "he1_04");
    check(show() == with && asked == first && map.describe().find("at he1_04") != std::string::npos, "the player goes on, nothing is read again");
    check(show(400) == with && asked == first && std::ranges::all_of(all, [&](const Sprite& p) { return in(p, 400); }), "nor for another size");
    check(show(400, 0) == 2, "no signs where none are asked for");
    strcpy(s.room, "dan_21");
    check(!show(), "a floor of the Pit has no page");
}

}  // namespace

void hud_chapter_tests() {
    known();
    marks();
    picture();
}
