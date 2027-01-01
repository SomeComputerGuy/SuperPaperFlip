// SPDX-License-Identifier: MPL-2.0
// The rooms of a part of the story, the ways between them and what is still there, by the save flags.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <tuple>

#include "hud/chapter.h"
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
    check(open("he1_01", 12) == 5 && open("he1_01", 14) == 6, "Bestovius' house comes with the story");
    check(open("he4_01", 40) < open("he4_01", 60) && open("he4_01", 421) == chapter_page(chapter_room("he4_01")).size(), "so do the rooms behind locked doors");
    const float street[3] = {350, 0, -300}, tower[3] = {-375, 1500, -150}, outside[3] = {0, 0, 1500};
    const int a = chapter_room("mac_02", street), b = chapter_room("mac_02", tower), c = chapter_room("mac_02", outside);
    check(a != b && b != c && a != c && !strcmp(chapter_room_name(b), "mac_02"), "the street, the tower and the outskirts are three places of one room");
    check(chapter_floor("mac_02", "mac_01") == 1 && chapter_floor("mac_02", "mac_09") == -1 && chapter_floor("mac_09", "mac_02") == 1 && chapter_floor("mac_02", "he1_01") == 0, "up is up");
    check(chapter_label("mac_02", tower, "ta1_01") == "3" && chapter_label("mac_02", street, "mac_09") == "place_town_01" && chapter_label("mac_06", street, "mac_02") == "place_town_02_out" && chapter_label("he1_01", street, "he1_02") == kRooms[chapter_room("he1_02")].number, "what is written at a way");
    check(chapter_person("mac_02", "dearu", at("mac_02", 20)) && !chapter_person("mac_02", "dearu", at("mac_02", 177)) && !chapter_person("mac_02", "man", at("mac_02", 20)) && !chapter_person("mac_01", "dodon", at("mac_01", 421)), "who is looked for");
    check(chapter_title("mac_02", tower) == "place_town_tw" && chapter_title("mac_02", street) == "place_town_02" && chapter_title("wa1_05", street).empty() && chapter_title("he1_01", street).empty(), "the title and the map call a place the same");
}

// The tables of the pages: a line begins at its door and runs over no room, and where there is none the numbers say where the door leads.
void ways() {
    for (const ChapterRoom& r : kRooms) check(r.page < 0 || r.number[0] || r.title[0], std::string(r.name) + " has a number or a name");
    for (const ChapterLink& w : kLinks) {
        const ChapterRoom& a = kRooms[w.a];
        const std::string name = std::string(a.name) + " to " + (w.b < 0 ? w.out : kRooms[w.b].name);
        if (w.b < 0) continue;
        const ChapterRoom& b = kRooms[w.b];
        if (!(w.what & ChapterLink::Line)) {
            check((a.number[0] || a.title[0]) && (b.number[0] || b.title[0]), name + ": both are marked");
            continue;
        }
        check(a.page == b.page, name + ": on one page");
        const float x[4] = {w.from_x, w.bend == 1 ? w.at : w.from_x, w.bend == 1 ? w.at : w.to_x, w.to_x}, y[4] = {w.from_y, w.bend == 2 ? w.at : w.from_y, w.bend == 2 ? w.at : w.to_y, w.to_y};
        for (int i = w.bend ? 0 : 2; i < 3; i++) {
            const float x0 = x[w.bend ? i : 0], y0 = y[w.bend ? i : 0], x1 = x[i + 1], y1 = y[i + 1];
            for (const ChapterRoom& r : kRooms)
                if (r.page == a.page) check(std::min(std::max(x0, x1), r.x + r.w) - std::max(std::min(x0, x1), r.x) < 0.01f || std::min(std::max(y0, y1), r.y + r.h) - std::max(std::min(y0, y1), r.y) < 0.01f, name + " does not run over " + r.name);
        }
        const auto edge = [](const ChapterRoom& r, float px, float py) { return px > r.x - 0.01f && px < r.x + r.w + 0.01f && py > r.y - 0.01f && py < r.y + r.h + 0.01f; };
        check(edge(a, w.from_x, w.from_y) && edge(b, w.to_x, w.to_y), name + " begins and ends at its rooms");
        // Beside, over or under its own door, and no other way's door is nearer: else it reads as the way of that one
        const auto sign = [](const ChapterRoom& r, float px, float py) { return std::pair{px, py + (r.what & ChapterRoom::Above ? 0 : std::min(r.y + r.h - py, 50 * r.h / (float)std::max(1, r.high[1] - r.low[1])))}; };
        const auto begins = [&](int of, int to, float px, float py, float dx, float dy) {
            const ChapterRoom& r = kRooms[of];
            const auto [sx, sy] = sign(r, dx, dy);
            if (const bool side = std::min(std::abs(px - r.x), std::abs(px - r.x - r.w)) < 0.01f; side ? std::abs(py - sy) > 0.17f : std::abs(px - sx) > 0.11f) return false;
            return std::ranges::none_of(kLinks, [&](const ChapterLink& o) {
                for (const auto& [room, other, ox, oy] : {std::tuple{(int)o.a, (int)o.b, o.ax, o.ay}, {(int)o.b, (int)o.a, o.bx, o.by}})
                    if (const auto [qx, qy] = sign(r, ox, oy); room == of && other != to && std::hypot(px - qx, py - qy) < std::hypot(px - sx, py - sy) - 0.02f) return true;
                return false;
            });
        };
        check(begins(w.a, w.b, w.from_x, w.from_y, w.ax, w.ay) && begins(w.b, w.a, w.to_x, w.to_y, w.bx, w.by), name + " begins and ends at its doors");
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
void pages() {
    const auto dot = [](auto&&) { static const ImagePtr one = Image::straight(4, 4, std::vector<uint8_t>(64, 255)); return one; };
    const auto tell = [](const Sprite& p) { return " " + p.text + " " + std::to_string((int)p.x) + " " + std::to_string((int)p.y) + " " + std::to_string((int)p.w) + "x" + std::to_string((int)p.h); };
    std::string cramped;
    for (const char* room : {"he1_01", "he2_01", "he3_01", "he4_01", "mi1_01", "mi2_01", "mi3_01", "mi4_01", "ta1_01", "ta2_01", "ta3_01", "ta4_01", "sp1_01", "sp2_01", "sp3_01", "sp4_01", "gn1_01", "gn2_01", "gn3_01", "gn4_01", "an1_01", "an2_01", "an3_01", "an4_01",
                             "wa1_02", "wa2_01", "wa3_01", "wa4_01", "ls1_01", "ls2_01", "ls3_01", "ls4_01", "mac_02", "mac_12"}) {
        State s = at(room, 421);
        for (uint32_t& f : s.flags) f = ~0u;
        for (const auto& [w, h] : {std::pair{1192.0f, 272.0f}, {590.0f, 556.0f}, {1192.0f, 400.0f}}) {
            if (const auto [wide, high] = chapter_size(chapter_room(room), s, 2); (w / wide < h / high) != (w < 600)) continue;  // the other arrangement is the one for it
            ChapterMap map([&](const std::string&, std::vector<uint8_t>&) { return false; }, dot, dot, [](const std::string&) { return std::string("1st Floor Outskirts"); });
            std::vector<Sprite> all;
            for (int i = 0; i < 2; i++) all = map.show(room, s, {0x4A7AD6, 0xBED4FA, 0x1E3C8C}, w, h, 1, 2, ~0u), map.finish();
            check(!all.empty(), std::string("a page for ") + room);
            for (const Sprite& p : all) {
                check(p.x >= -1 && p.y >= -1 && p.x + p.w <= w + 1 && p.y + p.h <= h + 1, std::string(room) + ": inside of the field " + std::to_string(p.x) + " " + std::to_string(p.y) + " " + std::to_string(p.w));
                if (!p.text.empty()) check(p.h >= 24, std::string(room) + ": a name is large enough to read");
                else if (p.h < 25) cramped += std::string(" ") + room + ":" + std::to_string((int)p.h) + "x" + std::to_string((int)p.w);
                for (const Sprite& o : all)
                    if (&o != &p && &o != &all[0] && &p != &all[0]) check(std::min(o.x + o.w, p.x + p.w) - std::max(o.x, p.x) < (o.text.empty() && p.text.empty() ? -2 : 2) || std::min(o.y + o.h, p.y + p.h) - std::max(o.y, p.y) < 2, std::string(room) + ": two signs or names on top of each other: " + tell(p) + tell(o));
            }
        }
    }
    check(cramped.empty(), "signs that are too small to read:" + cramped);
}

void picture() {
    int asked = 0;
    ChapterMap map([&](const std::string&, std::vector<uint8_t>&) { return asked++, false; }, [](art::Sign) { return Image::straight(4, 4, std::vector<uint8_t>(64, 255)); }, [](const std::string&) { return nullptr; });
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
    check(show(400) + 2 >= with && asked == first && std::ranges::all_of(all, [&](const Sprite& p) { return in(p, 400); }), "nor for another size");
    check(show(400, 0) && std::ranges::count_if(all, [](const Sprite& p) { return p.text.empty(); }) == 2, "the numbers, but no signs where none are asked for");
    const size_t without = all.size();
    all = map.show(s.room, s, tones, 1192, 400, 1, 0, ~0u);
    check(all.size() == without, "until the signs have their places the page stays as it was");
    map.finish(), all = map.show(s.room, s, tones, 1192, 400, 1, 0, ~0u);
    check(all.size() > without && asked == first, "then they are there");
    strcpy(s.room, "dan_21");
    check(!show(), "a floor of the Pit has no page");
    // A room whose name is not known in this language: the page is made once, not for each picture
    int names = 0;
    const auto other = [&](bool there) {
        ChapterMap map([](const std::string&, std::vector<uint8_t>&) { return false; }, [](art::Sign) { static const ImagePtr one = Image::straight(4, 4, std::vector<uint8_t>(64, 255)); return one; }, [](const std::string&) { static const ImagePtr one = Image::straight(4, 4, std::vector<uint8_t>(64, 255)); return one; },
                       [&](const std::string& key) { return names++, std::string(!there ? "" : key.starts_with("room_") ? kNameless : "Nom"); });
        for (int i = 0; i < 3; i++) map.show("mi3_01", at("mi3_01", 421), tones, 590, 556, 1, 2, ~0u), map.finish();
        const int before = names;
        map.show("mi3_01", at("mi3_01", 421), tones, 590, 556, 1, 2, ~0u);
        return names - before;
    };
    check(other(true) == 0, "no name is asked for again");
    check(other(false) > 0, "but for as long as the game's texts are not there");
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
    ways();
    marks();
    pages();
    picture();
}
