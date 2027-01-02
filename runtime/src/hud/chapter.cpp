// SPDX-License-Identifier: MPL-2.0
#include "chapter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <map>
#include <set>
#include <string_view>

#include "page.h"

namespace hud {

namespace {

#include "chapters.inc"

constexpr int kRoomCount = (int)std::size(kRooms);
static_assert(std::ranges::count_if(kLinks, [](const ChapterLink& l) { return (l.what & ChapterLink::Secret) != 0; }) <= 64);  // State::found has a bit for each

const std::map<int, std::vector<int>>& pages() {
    static const auto all = [] {
        std::map<int, std::vector<int>> to;
        for (int i = 0; i < kRoomCount; i++)
            if (kRooms[i].page >= 0) to[kRooms[i].page].push_back(i);
        return to;
    }();
    return all;
}

// The rooms of the disc by number: all parts of one have the number of the first
const std::array<int, kRoomCount>& whole_rooms() {
    static const auto all = [] {
        std::array<int, kRoomCount> to{};
        for (int i = 0; i < kRoomCount; i++) to[(size_t)i] = chapter_room(kRooms[i].name);
        return to;
    }();
    return all;
}

// What shows that a hidden way was found: what lies behind it and can be reached by no other.
struct HiddenWay {
    int link = 0;
    std::vector<int> behind;
    std::vector<const ChapterMark*> taken;  // things there; who has one was there
};
const std::vector<HiddenWay>& hidden_ways() {
    static const auto all = [] {
        const auto reached = [](int page, const ChapterLink* without) {
            std::set<int> seen;
            for (const int i : pages().at(page)) if (kRooms[i].what & ChapterRoom::Start) seen.insert(i);
            for (bool more = true; more;) {
                more = false;
                for (const ChapterLink& l : kLinks) {
                    if (l.b < 0 || kRooms[l.a].page != page || (without && l.what & ChapterLink::Secret && std::minmax(l.a, l.b) == std::minmax(without->a, without->b))) continue;
                    if (seen.contains(l.a) && seen.insert(l.b).second) more = true;
                    if (!(l.what & ChapterLink::OneWay) && seen.contains(l.b) && seen.insert(l.a).second) more = true;
                }
            }
            return seen;
        };
        std::vector<HiddenWay> to;
        for (int i = 0; i < (int)std::size(kLinks); i++) {
            const ChapterLink& l = kLinks[i];
            if (!(l.what & ChapterLink::Secret)) continue;
            HiddenWay& one = to.emplace_back();
            one.link = i;
            if (l.a == l.b || l.b < 0) continue;
            const std::set<int> with = reached(kRooms[l.a].page, nullptr), without = reached(kRooms[l.a].page, &l);
            std::ranges::set_difference(with, without, std::back_inserter(one.behind));
            if (l.what & ChapterLink::Plain && !std::ranges::binary_search(one.behind, (int)l.b)) one.behind.insert(std::ranges::lower_bound(one.behind, (int)l.b), l.b);
            for (const ChapterMark& m : kMarks)
                if (m.done >= 0 && (m.kind == ChapterMark::Chest || m.kind == ChapterMark::Item || m.kind == ChapterMark::Card || m.kind == ChapterMark::Key) && std::ranges::binary_search(one.behind, (int)m.room)) one.taken.push_back(&m);
        }
        return to;
    }();
    return all;
}
bool is_found(const ChapterLink& l, const State& s) {
    const std::vector<HiddenWay>& all = hidden_ways();
    const auto i = std::ranges::lower_bound(all, (int)(&l - kLinks), {}, &HiddenWay::link);
    return s.found >> (i - all.begin()) & 1 || (l.found >= 0 && s.story >= l.found) || std::ranges::any_of(i->taken, [&](const ChapterMark* m) { return s.flag((uint32_t)m->done); }) || (s.in_room() && std::ranges::binary_search(i->behind, chapter_room(s.room, s.place)));
}

// Both maps show a way by this: a hidden one once it is found, any other once it is open. A flag that opens a hidden way is set by who finds it.
bool open(const ChapterLink& l, const State& s, int spoilers) {
    const bool secret = l.what & ChapterLink::Secret;
    if (secret && is_found(l, s)) return true;
    return !(l.from >= 0 && s.story >= l.from && s.story <= l.to) && (l.flag < 0 || s.flag((uint32_t)l.flag)) && (!secret || l.flag >= 0 || spoilers >= kSpoilers - 1);
}
constexpr int kWorldEnds = 280;  // in 6-2
const char* number_of(int room, int story) {
    if (story < kWorldEnds)
        for (const auto& one : kEarlyNumbers)
            if (one.room == room) return one.number;
    return kRooms[room].number;
}
bool in_town(int room) { return !strncmp(kRooms[room].name, "mac_", 4); }
// What is written at a way: the parts of a town are known by their names, other rooms by their numbers
const char* written(int from, int to, int story) { return kRooms[to].title[0] && (!kRooms[to].number[0] || in_town(from) || in_town(to)) ? kRooms[to].title : number_of(to, story); }
// Under which button it is
art::Sign kind_of(const ChapterMark& m) {
    return m.kind == ChapterMark::Shop ? art::Sign::Shop : m.sign == art::Sign::Hint ? art::Sign::Places : art::group(m.sign);
}

bool is_there(const ChapterMark& m, const State& s) {
    return s.story >= m.from && s.story <= m.to && !(m.done >= 0 && s.flag((uint32_t)m.done)) && (m.needs < 0 || s.flag((uint32_t)m.needs));
}
// The map in the bag shows a treasure's place itself
bool shown(const ChapterMark& m, const State& s, int spoilers) {
    const int map = m.item - 234;
    return m.spoiler <= spoilers || (m.kind == ChapterMark::Treasure && map >= 0 && map < 64 && s.maps_owned[map / 32] >> map % 32 & 1);
}
}  // namespace

int chapter_room(const char* name) {
    static const auto all = [] {
        std::map<std::string_view, int> to;
        for (int i = 0; i < kRoomCount; i++) to.try_emplace(kRooms[i].name, i);
        return to;
    }();
    const auto i = all.find(name);
    return i == all.end() ? -1 : i->second;
}
int chapter_room(const char* name, const float (&place)[3]) {
    const int first = chapter_room(name);
    int best = first;
    float least = kMost;
    // Parts of a room stand next to each other in the table
    for (int i = std::max(first, 0); first >= 0 && i < kRoomCount && !strcmp(kRooms[i].name, name); i++) {
        float out = 0;
        for (int k = 0; k < 3; k++) out += std::max({(float)kRooms[i].low[k] - place[k], place[k] - (float)kRooms[i].high[k], 0.0f});
        if (out < least) least = out, best = i;
    }
    return best;
}
const char* chapter_room_name(int room) { return kRooms[room].name; }
void chapter_names(ChapterRoomName::Language language, std::string_view message, const std::function<std::string()>& text, std::map<std::string, std::string, std::less<>>& out) {
    for (const ChapterRoomName& one : kRoomNames) {
        const auto& place = one.in[language];
        if (!place.message || message != place.message) continue;
        std::string name;
        int letter = -1;
        for (const char c : text()) {
            if ((c & 0xC0) != 0x80) letter++;
            if (letter >= place.at + place.length) break;
            if (letter >= place.at) name += c == '\n' ? ' ' : c;
        }
        // It may stand in the middle of a sentence
        if (!name.empty() && name[0] >= 'a' && name[0] <= 'z') name[0] = (char)(name[0] - 'a' + 'A');
        uint32_t sum = 0x811C9DC5;
        for (const char c : name) sum = (sum ^ (uint8_t)c) * 0x01000193;
        if (sum != place.sum) continue;  // the texts of this copy are changed: something else can stand there
        out[one.room] = name;
    }
}
std::string chapter_title(const char* room, const float (&place)[3]) {
    const int here = chapter_room(room, place);
    return here >= 0 && !strncmp(kRooms[here].title, "place_", 6) ? kRooms[here].title : "";
}

const std::vector<int>& chapter_page(int room) {
    static const std::vector<int> kNone;
    if (room < 0) return kNone;
    const auto i = pages().find(kRooms[room].page);
    return i == pages().end() ? kNone : i->second;
}

std::vector<int> chapter_open(int room, const State& s, int spoilers) {
    const std::vector<int>& page = chapter_page(room);
    if (page.empty()) return {};
    const auto start = std::ranges::find_if(page, [](int i) { return kRooms[i].what & ChapterRoom::Start; });
    std::set<int> seen{start == page.end() ? page[0] : *start, room};
    for (bool more = true; more;) {
        more = false;
        for (const ChapterLink& l : kLinks) {
            if (l.b < 0 || kRooms[l.a].page != kRooms[room].page || seen.contains(l.a) == seen.contains(l.b) || !open(l, s, spoilers)) continue;
            if (seen.contains(l.b) && l.what & ChapterLink::OneWay) continue;
            seen.insert(l.a), seen.insert(l.b), more = true;
        }
    }
    return {seen.begin(), seen.end()};
}
const ChapterMark* chapter_person(const char* room, std::string_view name, const State& s) {
    for (const ChapterMark& m : kMarks)
        if ((m.kind == ChapterMark::Person || m.kind == ChapterMark::Shop) && m.name[0] && name == m.name && !strcmp(kRooms[m.room].name, room) && is_there(m, s)) return &m;
    return nullptr;
}
int chapter_floor(const char* room, const char* to) {
    for (const ChapterLink& l : kLinks) {
        if (l.kind != ChapterLink::Lift || l.b < 0) continue;
        const bool there = !strcmp(kRooms[l.a].name, room) && !strcmp(kRooms[l.b].name, to), back = !strcmp(kRooms[l.b].name, room) && !strcmp(kRooms[l.a].name, to);
        if (there || back) return (l.by > l.ay) == there ? 1 : -1;
    }
    return 0;
}

namespace {

// How far a place is from the door at one end of a way, as the page of the room has them
float from_door(const ChapterLink& l, bool at_b, const float (&place)[3]) {
    const ChapterRoom& r = kRooms[at_b ? l.b : l.a];
    const auto part = [&](int axis) { return (place[axis] - (float)r.low[axis]) / std::max(1.0f, (float)(r.high[axis] - r.low[axis])); };
    const float x = r.what & ChapterRoom::Turned ? 1 - part(0) : part(0), y = r.what & ChapterRoom::Above ? 1 - part(2) : part(1);
    return std::hypot(r.x + r.w * x - (at_b ? l.bx : l.ax), r.y + r.h * y - (at_b ? l.by : l.ay));
}

}  // namespace

ChapterWay chapter_way(const State& s, int spoilers, const char* room, const float (&place)[3], const char* to) {
    const int here = chapter_room(room, place), there = to ? chapter_room(to) : -1;
    if (here < 0) return {true, {}};
    constexpr const char* kChapters[] = {"he", "mi", "ta", "sp", "gn", "wa", "an", "ls"};
    constexpr int kDoorsFrom[] = {11, 66, 101, 129, 179, 225, 307, 0};  // the door to a chapter comes with its Pure Heart
    for (int i = 0; i < 8 && to && in_town(here); i++)
        if (!strncmp(to, kChapters[i], 2)) return {s.story >= kDoorsFrom[i], std::to_string(i + 1)};
    const std::array<int, kRoomCount>& whole = whole_rooms();
    const int from = whole[(size_t)here];
    const ChapterRoom& r = kRooms[here];
    const ChapterLink* best = nullptr;
    float least = to ? kMost : 0.2f * std::max(r.w, r.h);
    bool from_b = false;
    for (const ChapterLink& l : kLinks) {
        if (!to && l.kind != ChapterLink::Warp && l.kind != ChapterLink::Hole) continue;
        for (const bool at_b : {false, true}) {
            const int own = at_b ? l.b : l.a, other = at_b ? l.a : l.b;
            if (own < 0 || whole[(size_t)own] != from || (!to && at_b && l.what & ChapterLink::OneWay)) continue;
            if (to && (there >= 0 ? other < 0 ? !l.out[0] || !in_town(there) || kRooms[there].page == r.page || !strcmp(l.out, "town_ura") != !strncmp(kRooms[there].title, "place_town_ura", 14) : whole[(size_t)other] != there : other < 0 || strcmp(kRooms[other].title, to))) continue;
            if (const float far = from_door(l, at_b, place); far < least) least = far, best = &l, from_b = at_b;
        }
    }
    if (!best) return {true, there >= 0 && (in_town(here) || in_town(there)) ? kRooms[there].title : to && there < 0 ? to : ""};
    const int other = from_b ? best->a : best->b;
    const std::vector<int> known = chapter_open(here, s, spoilers);
    const bool shown = open(*best, s, spoilers) && std::ranges::binary_search(known, (int)best->a) && (best->b < 0 || std::ranges::binary_search(known, (int)best->b));
    return {shown, best->a == best->b || other < 0 ? best->out : written(from_b ? best->b : best->a, other, s.story)};
}
uint64_t chapter_found(const State& before, const State& now) {
    if (!before.in_room() || !now.in_room()) return 0;
    const int was = chapter_room(before.room, before.place), is = chapter_room(now.room, now.place);
    if (was < 0 || is < 0) return 0;
    const std::array<int, kRoomCount>& whole = whole_rooms();
    const bool same = whole[(size_t)was] == whole[(size_t)is];
    const auto moved = [&] { return std::fabs(now.place[0] - before.place[0]) + std::fabs(now.place[1] - before.place[1]) + std::fabs(now.place[2] - before.place[2]); };
    constexpr float kJump = 60;  // nobody walks so far from one look to the next
    if (same && was == is && moved() < kJump) return 0;
    const ChapterLink* best = nullptr;
    float least = same && was == is ? 0.3f : kMost;
    for (const ChapterLink& l : kLinks) {
        if (l.b < 0) continue;
        for (const bool back : {false, true}) {
            const int from = back ? l.b : l.a, to = back ? l.a : l.b;
            if ((back && l.what & ChapterLink::OneWay) || (same ? from != was || to != is : whole[(size_t)from] != whole[(size_t)was] || whole[(size_t)to] != whole[(size_t)is])) continue;
            if (const float far = from_door(l, back, before.place) + (same && was == is ? from_door(l, !back, now.place) : 0); far < least) least = far, best = &l;
        }
    }
    if (!best || !(best->what & ChapterLink::Secret)) return 0;
    const std::vector<HiddenWay>& all = hidden_ways();
    return uint64_t{1} << (std::ranges::lower_bound(all, (int)(best - kLinks), {}, &HiddenWay::link) - all.begin());
}

Counts chapter_counts(int room, const State& s, int spoilers) {
    Counts out{};
    for (const ChapterMark& m : kMarks)
        if (m.room == room && is_there(m, s) && shown(m, s, spoilers)) out[(size_t)kind_of(m)] += m.count;
    return out;
}
Counts chapter_taken(int room, const State& s, int spoilers) {
    Counts out{};
    for (const ChapterMark& m : kMarks) {
        const bool flagged = m.done >= 0 && s.flag((uint32_t)m.done), passed = m.done < 0 && s.story > m.to;
        if (m.room == room && kind_of(m) == art::Sign::Things && (flagged || passed) && shown(m, s, spoilers)) out[(size_t)art::Sign::Things] += m.count;
    }
    return out;
}
bool chapter_hides(int room, const State& s, int spoilers) {
    return std::ranges::any_of(kMarks, [&](const ChapterMark& m) { return m.room == room && is_there(m, s) && !shown(m, s, spoilers); });
}

ChapterTables chapter_tables() { return {kRooms, kLinks, kMarks}; }
WayIs chapter_way_is(const ChapterLink& l, const State& s, int spoilers) {
    if (open(l, s, spoilers)) return WayIs::Open;
    return l.what & ChapterLink::Secret ? WayIs::Hidden : WayIs::Shut;
}
bool chapter_there(const ChapterMark& m, const State& s, int spoilers) { return is_there(m, s) && shown(m, s, spoilers); }
art::Sign chapter_button(const ChapterMark& m) { return kind_of(m); }
std::string chapter_written(int from, int to, const State& s) { return written(from, to, s.story); }
const char* chapter_number(int room, const State& s) { return number_of(room, s.story); }

namespace {
std::vector<int> cards_of(int room) {
    if (room < 0) return {};
    const auto part = [](int r) { return kRooms[r].page >= 0 ? std::to_string(kRooms[r].page) : std::string(kRooms[r].name, 3); };
    const std::string own = part(room);
    std::vector<int> out;
    for (const ChapterCard& c : kCards)
        if (part(c.room) == own && std::ranges::find(out, (int)c.card) == out.end()) out.push_back(c.card);
    return out;
}
}
int chapter_card_count(int room) { return (int)cards_of(room).size(); }
std::vector<int> chapter_cards(int room, const State& s) {
    std::vector<int> out = cards_of(room);
    std::erase_if(out, [&](int card) { return s.cards[(card - 282) / 32] >> (card - 282) % 32 & 1; });
    return out;
}
// The game takes the first text whose number is not below the story's.
int chapter_fortune(const State& s) {
    const auto i = std::ranges::lower_bound(kFortunes, s.story);
    return i == std::end(kFortunes) ? -1 : (int)(i - std::begin(kFortunes));
}

}  // namespace hud
