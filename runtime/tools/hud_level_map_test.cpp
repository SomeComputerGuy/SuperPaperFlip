// SPDX-License-Identifier: MPL-2.0
// The maps of the levels that have a layout: whether the layouts are whole, and whether the two maps say the same.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

#include "hud/level_map.h"
#include "hud/page.h"
#include "system_test.h"

namespace {

using namespace hud;
#include "hud/layouts.inc"

const ChapterTables all = chapter_tables();

void layouts() {
    for (const MapLevel& l : kMapLevels) {
        const std::string of = all.rooms[(size_t)kMapRooms[l.room].room].name;
        const auto rooms = std::span(kMapRooms).subspan((size_t)l.room, (size_t)l.rooms);
        std::set<int> has;
        for (const MapRoom& r : rooms) has.insert(r.room);
        size_t of_page = 0;
        for (const ChapterRoom& r : all.rooms) of_page += r.page == l.page;
        check(has.size() == rooms.size() && of_page == rooms.size(), of + ": each room once");
        for (const MapRoom& a : rooms)
            for (const MapRoom& b : rooms) {
                if (a.room >= b.room) continue;
                const bool apart = a.x + a.across[1] - a.across[0] <= b.x || b.x + b.across[1] - b.across[0] <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
                check(apart, of + ": " + all.rooms[(size_t)a.room].title + all.rooms[(size_t)a.room].number + " lies over " + all.rooms[(size_t)b.room].number);
            }
        std::map<std::string, std::vector<int>> letters;
        size_t ways = 0;
        for (const MapWay& w : std::span(kMapWays).subspan((size_t)l.way, (size_t)l.ways)) {
            const ChapterLink& k = all.links[(size_t)w.link];
            check(has.contains(k.a) && (k.b < 0 || has.contains(k.b)), of + ": a way of this level");
            check(k.b < 0 || !w.letter[0] != !w.passage, of + ": a way is a passage, or has a letter");
            if (w.letter[0] && k.b >= 0) letters[w.letter].push_back(k.b);
            ways++;
        }
        size_t should = 0;
        for (const ChapterLink& k : all.links) should += has.contains(k.a) && k.a != k.b;
        check(ways == should, of + ": each way once");
        for (const auto& [letter, to] : letters) check(std::ranges::all_of(to, [&](int b) { return b == to[0]; }), of + ": " + letter + " leads to one place");
        for (const MapGoal& g : std::span(kMapGoals).subspan((size_t)l.goal, (size_t)l.goals)) check(g.from <= g.to && (g.room < 0 || has.contains(g.room)), of + ": a goal of this level");
    }
    check(std::ranges::is_sorted(kMapDepths, {}, &MapDepth::mark), "depths are in order");
}

void picture() {
    LevelMap map([](const std::string&, std::vector<uint8_t>&) { return false; }, [](art::Sign) { static const ImagePtr one = Image::straight(4, 4, std::vector<uint8_t>(64, 255)); return one; },
                 [](const std::string&) { static const ImagePtr one = Image::straight(4, 4, std::vector<uint8_t>(64, 255)); return one; }, [](const std::string& key) { return key; }, nullptr);
    const Tones tones{0x4A7AD6, 0xBED4FA, 0x1E3C8C};
    const auto live = std::make_shared<Live>();
    std::vector<Sprite> level, room;
    const auto show = [&](const State& s, float w, float h, const char* to = nullptr) {
        strcpy(live->room, s.room);
        for (int i = 0; i < 2; i++) map.look(to ? to : s.room, s, live, tones, 1, 0, ~0u), level = map.level(w, h), room = map.room(w, h / 2, 1, false), map.finish();
        map.look(to ? to : s.room, s, live, tones, 1, 0, ~0u), level = map.level(w, h), room = map.room(w, h / 2, 1, false);
    };
    const auto inside = [](const std::vector<Sprite>& all, float w, float h) { return std::ranges::all_of(all, [&](const Sprite& p) { return p.x >= -1 && p.y >= -1 && p.x + p.w <= w + 1 && p.y + p.h <= h + 1; }); };
    const auto texts = [](const std::vector<Sprite>& all) { std::multiset<std::string> out; for (const Sprite& p : all) if (!p.text.empty()) out.insert(p.text); return out; };
    for (const MapLevel& l : kMapLevels)
        for (const MapRoom& r : std::span(kMapRooms).subspan((size_t)l.room, (size_t)l.rooms)) {
            const ChapterRoom& of = all.rooms[(size_t)r.room];
            State s{};
            s.steps = 1, s.sequence = kGame, s.stage = 2, strcpy(s.room, of.name);
            for (int i = 0; i < 3; i++) s.place[i] = (float)(of.low[i] + of.high[i]) / 2;
            if (chapter_room(s.room, s.place) != r.room) continue;  // it has a page of its own
            for (const bool done : {false, true}) {
                s.story = done ? 421 : 43;
                std::ranges::fill(s.flags, done ? ~0u : 0u);
                show(s, 1192, 390);
                const std::string where = std::string(of.name) + " at " + std::to_string(s.story);
                check(level.size() > 2 && !room.empty(), where + ": both maps");
                check(inside(level, 1192, 390), where + ": all of it on the level's map");
                // What stands at a door here stands at it there too
                const auto here = texts(room), there = texts(level);
                for (const Sprite& p : room) if (p.disc) check(there.contains(p.text), where + ": letter " + p.text + " is on both maps");
                for (const Sprite& p : level) if (p.disc && done) check(there.count(p.text) >= 2 && there.count(p.text) <= 3, where + ": letter " + p.text + " stands at both ends");
                show(s, 590, 900);
                check(inside(level, 590, 900), where + ": on a high one too");
            }
        }
    State s{};
    s.steps = 1, s.sequence = kGame, s.stage = 2, s.story = 50, strcpy(s.room, "he4_05");
    show(s, 1192, 390, "he4_06");
    check(level.empty() && room.empty(), "on the way to another room nothing is shown");
    check(!LevelMap::has(chapter_room("he1_01")) && !LevelMap::has(-1), "other levels have no layout");
}

}  // namespace

void hud_level_map_tests() {
    layouts();
    picture();
}
