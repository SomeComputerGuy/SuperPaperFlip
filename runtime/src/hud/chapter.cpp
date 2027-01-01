// SPDX-License-Identifier: MPL-2.0
#include "chapter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>

#include "page.h"
#include "rooms.h"
#include "side_view.h"
#include "work.h"

namespace hud {

namespace {

#include "chapters.inc"

constexpr int kRoomCount = (int)std::size(kRooms);
static_assert(std::ranges::count_if(kLinks, [](const ChapterLink& l) { return (l.what & ChapterLink::Secret) != 0; }) <= 64);  // State::found has a bit for each
constexpr float kPi = 3.14159265f;
constexpr uint32_t kHalo = 0xFFFAEB;
constexpr float kWidest = 190, kHighest = 150;  // of the page's own measure, in units of the design
constexpr float kMargin = 12, kLabelMost = 34, kLabelLeast = 24, kNumberMost = 32, kHeadMost = 50, kHeadLeast = 34, kApart = 3;
constexpr float kSigns[] = {48, 42, 36, 31, 26};  // how high signs are: as high as all of a room find place in it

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
Rect around(const std::vector<int>& rooms) {
    float left = kMost, low = kMost, right = kLeast, high = kLeast;
    for (const int i : rooms) {
        const ChapterRoom& r = kRooms[i];
        left = std::min(left, r.x), low = std::min(low, r.y), right = std::max(right, r.x + r.w), high = std::max(high, r.y + r.h);
    }
    return {left, low, right - left, high - low};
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
void dot(Raster& to, float x, float y, float r, uint32_t rgb) {
    Outline round;
    constexpr int n = 12;
    for (int i = 0; i < n; i++) {
        const float a = 2 * kPi * (float)i / n, b = 2 * kPi * (float)(i + 1) / n;
        round.push_back({{x, x + r * std::cos(a), x + r * std::cos(b)}, {y, y + r * std::sin(a), y + r * std::sin(b)}});
    }
    to.fill(to.mask(round), rgb);
}

void box(Outline& to, float x, float y, float w, float h) {
    to.push_back({{x, x + w, x + w}, {y, y, y + h}});
    to.push_back({{x, x + w, x}, {y, y + h, y + h}});
}
Outline rounded(const Rect& r, float round) {
    Outline to;
    box(to, r.x + round, r.y, r.w - 2 * round, r.h), box(to, r.x, r.y + round, r.w, r.h - 2 * round);
    constexpr int n = 6;
    for (int corner = 0; corner < 4; corner++) {
        const float x = corner == 1 || corner == 2 ? r.x + round : r.right() - round, y = corner > 1 ? r.y + round : r.bottom() - round;
        for (int i = 0; i < n; i++) {
            const float from = kPi / 2 * ((float)corner + (float)i / n), to_ = from + kPi / 2 / n;
            to.push_back({{x, x + round * std::cos(from), x + round * std::cos(to_)}, {y, y + round * std::sin(from), y + round * std::sin(to_)}});
        }
    }
    return to;
}

struct Spot { float x, y; };
float gap_between(const Rect& a, const Rect& b) { return std::hypot(std::max({a.x - b.right(), b.x - a.right(), 0.0f}), std::max({a.y - b.bottom(), b.y - a.bottom(), 0.0f})); }
// How clearly something belongs to a door: of two that it touches to the one that it stands over
float away(const Rect& a, const Rect& door) { return gap_between(a, door) + 0.3f * std::hypot(a.x + a.w / 2 - door.x - door.w / 2, a.y + a.h / 2 - door.y - door.h / 2); }
float between(const Spot& a, const Spot& b) { return std::hypot(b.x - a.x, b.y - a.y); }
void bar(Outline& to, const Spot& a, const Spot& b, float half) {  // a line with square ends
    const float far = std::max(0.01f, between(a, b)), dx = (b.x - a.x) / far * half, dy = (b.y - a.y) / far * half;
    const Spot p[4] = {{a.x - dx - dy, a.y - dy + dx}, {a.x - dx + dy, a.y - dy - dx}, {b.x + dx + dy, b.y + dy - dx}, {b.x + dx - dy, b.y + dy + dx}};
    to.push_back({{p[0].x, p[1].x, p[2].x}, {p[0].y, p[1].y, p[2].y}}), to.push_back({{p[0].x, p[2].x, p[3].x}, {p[0].y, p[2].y, p[3].y}});
}
// with its point at `at`, seen from `from`
void tip(Outline& to, const Spot& from, const Spot& at, float size) {
    const float far = std::max(0.01f, between(from, at)), dx = (at.x - from.x) / far * size, dy = (at.y - from.y) / far * size;
    to.push_back({{at.x, at.x - dx - 0.8f * dy, at.x - dx + 0.8f * dy}, {at.y, at.y - dy + 0.8f * dx, at.y - dy - 0.8f * dx}});
}

constexpr uint32_t kLiftDark = 0x1E3350, kLiftBlue = 0x4C78B4, kPipeDark = 0x1C4A20, kPipeGreen = 0x3F9A46, kPipeLight = 0x9CDC96, kDoorDark = 0x4A2C18, kDoorLight = 0xF4C46A;

// Each kind of way has its own look: a lift is a shaft with arrows up and down, a pipe a green tube, a door a bridge from wall to wall,
// a ladder has rungs; where one falls, or where a story takes one, there are dots.
void way(Raster& to, const ChapterLink& l, const std::vector<Spot>& line, float u) {
    const auto stroke = [&](float half, uint32_t rgb) {
        Outline all;
        for (size_t i = 0; i + 1 < line.size(); i++) bar(all, line[i], line[i + 1], half * u);
        to.fill(to.mask(all), rgb);
    };
    const auto along = [&](float step, auto&& each, int fewest = 1) {  // at even distances, from the middle of the first step
        float all = 0, done = 0;
        for (size_t i = 0; i + 1 < line.size(); i++) all += between(line[i], line[i + 1]);
        const int n = std::max(fewest, (int)(all / (step * u)));
        int k = 0;
        for (size_t i = 0; i + 1 < line.size(); i++) {
            const float far = between(line[i], line[i + 1]);
            for (; k < n && ((float)k + 0.5f) * all / (float)n <= done + far + 0.01f; k++) {
                const float t = (((float)k + 0.5f) * all / (float)n - done) / std::max(0.01f, far);
                each(k, Spot{lerp(line[i].x, line[i + 1].x, t), lerp(line[i].y, line[i + 1].y, t)}, line[i], line[i + 1]);
            }
            done += far;
        }
    };
    const Spot& last = line.back();
    const bool one_way = l.what & ChapterLink::OneWay;
    Outline marks;
    switch (l.kind) {
        case ChapterLink::Lift:
            stroke(11, kPaper), stroke(9.5f, kLiftDark), stroke(7.5f, kLiftBlue);
            along(20, [&](int k, const Spot& p, const Spot& a, const Spot& b) {
                const float far = std::max(0.01f, between(a, b)), dx = (b.x - a.x) / far * 6 * u, dy = (b.y - a.y) / far * 6 * u;
                if (k & 1) tip(marks, {p.x + dx, p.y + dy}, {p.x - dx, p.y - dy}, 10 * u);
                else tip(marks, {p.x - dx, p.y - dy}, {p.x + dx, p.y + dy}, 10 * u);
            }, 2);  // every lift goes both ways
            to.fill(to.mask(marks), 0xFFFFFF);
            return;
        case ChapterLink::Pipe:
            stroke(8, kPaper), stroke(6.5f, kPipeDark), stroke(4.5f, kPipeGreen), stroke(1.2f, kPipeLight);
            break;
        case ChapterLink::Door:
            stroke(6, kDoorDark), stroke(3.5f, kDoorLight);
            break;
        case ChapterLink::Steps:
            stroke(8, kDoorDark), stroke(5.5f, kPaper);
            along(8, [&](int, const Spot& p, const Spot& a, const Spot& b) {
                const float far = std::max(0.01f, between(a, b)), dx = (b.x - a.x) / far * 6 * u, dy = (b.y - a.y) / far * 6 * u;
                bar(marks, {p.x - dy, p.y + dx}, {p.x + dy, p.y - dx}, 1.3f * u);
            });
            to.fill(to.mask(marks), kDoorDark);
            return;
        default:
            along(12, [&](int, const Spot& p, const Spot&, const Spot&) { dot(to, p.x, p.y, 3.4f * u, kPath); });
    }
    if (!one_way && l.kind != ChapterLink::Hole) return;
    const Spot& before = line[line.size() - 2];
    tip(marks, before, last, 17 * u);
    to.fill(to.mask(marks, 2 * u), 0xFFFFFF), to.fill(to.mask(marks), l.kind == ChapterLink::Pipe ? kPipeDark : kPath);
}
// Where a way begins stands what the player looks for there: a door, a pipe's lip, the plate of a lift, rungs, a hole.
std::pair<float, float> mouth_size(ChapterLink::Kind kind) {
    switch (kind) {
        case ChapterLink::Door: return {18, 26};
        case ChapterLink::Pipe: return {24, 24};
        case ChapterLink::Lift: return {19, 26};
        case ChapterLink::Steps: return {16, 26};
        case ChapterLink::Path: return {26, 9};
        default: return {20, 20};
    }
}
void mouth(Raster& to, ChapterLink::Kind kind, const Rect& r, float u) {
    Outline dark, light, more;
    const float x = r.x, y = r.y, w = r.w, h = r.h;
    switch (kind) {
        case ChapterLink::Door:
            box(dark, x, y, w, h), box(light, x + 3 * u, y + 3 * u, w - 6 * u, h - 3 * u), box(more, x + w - 7 * u, y + h / 2, 2.5f * u, 4 * u);
            to.fill(to.mask(dark, 1.5f * u), kHalo), to.fill(to.mask(dark), kDoorDark), to.fill(to.mask(light), kDoorLight), to.fill(to.mask(more), kDoorDark);
            return;
        case ChapterLink::Pipe:
            box(dark, x + 3 * u, y, w - 6 * u, h), box(dark, x, y, w, 10 * u), box(light, x + 5 * u, y + 11 * u, w - 10 * u, h - 11 * u), box(light, x + 2 * u, y + 2 * u, w - 4 * u, 6 * u);
            to.fill(to.mask(dark, 1.5f * u), kHalo), to.fill(to.mask(dark), kPipeDark), to.fill(to.mask(light), kPipeGreen);
            return;
        case ChapterLink::Lift:
            box(dark, x, y, w, h), tip(light, {x + w / 2, y + h}, {x + w / 2, y + 3 * u}, 8 * u), tip(light, {x + w / 2, y}, {x + w / 2, y + h - 3 * u}, 8 * u);
            to.fill(to.mask(dark, 1.5f * u), kHalo), to.fill(to.mask(dark), kLiftBlue), to.fill(to.mask(light), 0xFFFFFF);
            return;
        case ChapterLink::Steps:
            box(dark, x, y, 3 * u, h), box(dark, x + w - 3 * u, y, 3 * u, h);
            for (int i = 0; i < 4; i++) box(dark, x, y + (3 + 6 * (float)i) * u, w, 2.5f * u);
            to.fill(to.mask(dark, 1.5f * u), kHalo), to.fill(to.mask(dark), kDoorDark);
            return;
        case ChapterLink::Path:
            for (int i = 0; i < 3; i++) dot(to, x + w * ((float)i + 0.5f) / 3, y + h / 2, 3.4f * u, kPath);
            return;
        default:
            dot(to, x + w / 2, y + h / 2, w / 2 + 1.5f * u, kHalo), dot(to, x + w / 2, y + h / 2, w / 2, 0x8C7CC8), dot(to, x + w / 2, y + h / 2, w / 2 - 3.5f * u, 0x241C40);
    }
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
std::pair<float, float> chapter_size(int room, const State& s, int spoilers) {
    const Rect r = around(chapter_open(room, s, spoilers));
    return {r.w, r.h};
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
            if (own < 0 || whole[(size_t)own] != from) continue;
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
bool chapter_hides(int room, const State& s, int spoilers) {
    return std::ranges::any_of(kMarks, [&](const ChapterMark& m) { return m.room == room && is_there(m, s) && !shown(m, s, spoilers); });
}

std::vector<int> chapter_cards(int room, const State& s) {
    if (room < 0) return {};
    const auto part = [](int r) { return kRooms[r].page >= 0 ? std::to_string(kRooms[r].page) : std::string(kRooms[r].name, 3); };
    const std::string own = part(room);
    std::vector<int> out;
    for (const ChapterCard& c : kCards) {
        const int bit = c.card - 282;
        if (part(c.room) == own && !(s.cards[bit / 32] >> bit % 32 & 1) && std::ranges::find(out, (int)c.card) == out.end()) out.push_back(c.card);
    }
    return out;
}
// The game takes the first text whose number is not below the story's.
int chapter_fortune(const State& s) {
    const auto i = std::ranges::lower_bound(kFortunes, s.story);
    return i == std::end(kFortunes) ? -1 : (int)(i - std::begin(kFortunes));
}

struct ChapterMap::Page {
    std::function<bool(const std::string&, std::vector<uint8_t>&)> file;
    std::function<ImagePtr(art::Sign)> sign;
    std::function<ImagePtr(const std::string&)> person;
    Words words;
    std::function<ImagePtr(int)> item;
    std::map<int, std::pair<ImagePtr, ImagePtr>> things;  // the picture of an item, and the same with a rim

    struct Key {  // what the picture shows
        int page = -1, room = -1;  // the first room of it, the player's
        float w = 0, h = 0, unit = 0;
        Tones tones{};
        std::vector<int> open;
        std::vector<bool> links;
        bool operator==(const Key&) const = default;
    };
    struct Drawn {
        Key key;
        ImagePtr image;
    };
    int spoilers = 0;
    State now{};
    std::string told;  // what is on it, in words (tools)

    // of the thread's own
    std::map<int, std::shared_ptr<const Live>> rooms;
    std::shared_ptr<const Drawn> last;

    // The page's measure on the field. Across and down have a scale of their own, so that all of the field is used; what is left, right, above and below stays that.
    struct Frame {
        float x, y, across, up;
        Spot at(float px, float py) const { return {x + px * across, y - py * up}; }
        Rect of(int room) const {
            const ChapterRoom& r = kRooms[room];
            const Spot p = at(r.x, r.y + r.h);
            return {p.x, p.y, r.w * across, r.h * up};
        }
    };
    static Frame frame(const Key& k) {
        Rect all = around(k.open);
        for (size_t i = 0; i < std::size(kLinks); i++) {  // and the lines, that go round a room at the edge
            const ChapterLink& l = kLinks[i];
            if (!k.links[i] || !(l.what & ChapterLink::Line) || !l.bend) continue;
            if (l.bend == 1) all = {std::min(all.x, l.at), all.y, std::max(all.right(), l.at) - std::min(all.x, l.at), all.h};
            else all = {all.x, std::min(all.y, l.at), all.w, std::max(all.bottom(), l.at) - std::min(all.y, l.at)};
        }
        const float m = kMargin * k.unit;
        float across = std::min((k.w - 2 * m) / all.w, kWidest * k.unit), up = std::min((k.h - 2 * m) / all.h, kHighest * k.unit);
        across = std::min(across, 3 * up), up = std::min(up, 1.8f * across);
        return {k.w / 2 - (all.x + all.w / 2) * across, k.h / 2 + (all.y + all.h / 2) * up, across, up};
    }

    static std::vector<Spot> line_of(const Frame& f, const ChapterLink& l) {
        const Spot a = f.at(l.from_x, l.from_y), b = f.at(l.to_x, l.to_y);
        std::vector<Spot> all{a};
        if (l.bend == 1) all.push_back(f.at(l.at, l.from_y)), all.push_back(f.at(l.at, l.to_y));
        if (l.bend == 2) all.push_back(f.at(l.from_x, l.at)), all.push_back(f.at(l.to_x, l.at));
        all.push_back(b);
        for (size_t i = all.size(); i-- > 1;)
            if (all.size() > 2 && between(all[i - 1], all[i]) < 0.5f) all.erase(all.begin() + (long)i - (i + 1 == all.size()));
        return all;
    }
    // What stands at the ends of the ways, in the order of the table
    struct Mouth {
        int link, room;
        bool at_b;
        Rect at;
        float own;   // where its middle would be if it were the only one
        int same;    // the first of those that are one door: each of them leads elsewhere
        bool operator==(const Mouth&) const = default;
    };
    // Nothing where a town's lift or street goes on right at the edge
    static std::optional<Rect> mouth_of(const Frame& f, const ChapterLink& l, bool at_b, float u) {
        const int room = at_b ? l.b : l.a;
        if (room < 0 || l.what & ChapterLink::Near || (l.what & ChapterLink::Line && (in_town(room) || l.kind == ChapterLink::Path)) || (l.b < 0 && !l.out[0])) return std::nullopt;
        if (at_b && l.what & ChapterLink::OneWay) return std::nullopt;  // there one only comes out
        const Rect c = f.of(room);
        const auto [w, h] = mouth_size(l.kind);
        const Spot p = at_b ? f.at(l.bx, l.by) : f.at(l.ax, l.ay);
        const float x = std::clamp(p.x - w * u / 2, c.x + 2 * u, std::max(c.x + 2 * u, c.right() - (w + 2) * u)), y = std::clamp(p.y - h * u, c.y + 2 * u, std::max(c.y + 2 * u, c.bottom() - (h + 1) * u));
        return Rect{x, y, w * u, h * u};
    }
    static std::vector<Mouth> mouths_of(const Key& k, const Frame& f) {
        const float u = k.unit, gap = 2 * u;
        std::vector<Mouth> all;
        for (int i = 0; i < (int)std::size(kLinks); i++)
            for (const bool end : {false, true}) {
                const auto at = k.links[(size_t)i] ? mouth_of(f, kLinks[i], end, u) : std::nullopt;
                if (!at) continue;
                const int room = end ? kLinks[i].b : kLinks[i].a;
                const auto same = std::ranges::find_if(all, [&](const Mouth& o) { return o.room == room && kLinks[o.link].kind == kLinks[i].kind && std::fabs(o.at.x - at->x) < u && std::fabs(o.at.y - at->y) < u; });
                all.push_back({i, room, end, *at, at->x + at->w / 2, same == all.end() ? (int)all.size() : same->same});
            }
        // Doors that would stand on each other move aside, in their order; one with a line above or below it stays over it
        const auto weight = [&](const Mouth& m) { return kLinks[m.link].what & ChapterLink::Line && kLinks[m.link].bend == 0 ? 0.15f : 1.0f; };
        for (int turn = 0; turn < 60; turn++) {
            bool moved = false;
            for (size_t i = 0; i < all.size(); i++) {
                for (size_t n = i + 1; n < all.size(); n++) {
                    Mouth &a = all[i], &b = all[n];
                    if (a.room != b.room || a.same != (int)i || b.same != (int)n) continue;
                    const float over = std::min(a.at.right(), b.at.right()) + gap - std::max(a.at.x, b.at.x);
                    if (over < 0.1f || std::min(a.at.bottom(), b.at.bottom()) + gap / 2 <= std::max(a.at.y, b.at.y)) continue;
                    const float right = b.own > a.own || (b.own == a.own && b.at.x >= a.at.x) ? 1.0f : -1.0f, all_of = weight(a) + weight(b);
                    const float far = right * (b.at.x + b.at.w / 2 - a.at.x - a.at.w / 2) < 0 ? std::min(over, 4 * u) : over;
                    const Rect c = f.of(a.room);
                    const auto put = [&](Rect& r, float by) { r.x = std::clamp(r.x + by, c.x + u, std::max(c.x + u, c.right() - r.w - u)); };
                    put(a.at, -right * far * weight(a) / all_of), put(b.at, right * far * weight(b) / all_of);
                    moved = true;
                }
            }
            if (!moved) break;
        }
        for (Mouth& m : all) m.at = all[(size_t)m.same].at;
        return all;
    }

    std::shared_ptr<const Live> shapes(int room) {
        const auto [shape, first] = rooms.try_emplace(room);
        if (first) {
            std::vector<uint8_t> packed;
            std::string err;
            if (file(std::string("map/") + kRooms[room].file + ".bin", packed)) shape->second = read_room(kRooms[room].file, packed, err);
        }
        return shape->second;
    }
    // The ground of a room fills its place as the ways and the signs are measured: from end to end.
    void ground(Raster& to, int room, const Rect& r, const Tones& tones, float unit) {
        const ChapterRoom& of = kRooms[room];
        const std::shared_ptr<const Live> live = of.page == kRooms[chapter_room(of.name)].page ? shapes(room) : nullptr;
        if (!live || of.low[0] >= of.high[0]) return;
        const bool above = of.what & ChapterRoom::Above;
        std::vector<uint8_t> fate;
        // Posts, poles and little bits of ground are no help to know a room by, where it is as small as here
        Live plain = *live;
        for (size_t i = 0; i < plain.shapes.size(); i++) {
            const Shape& s = *plain.shapes[i];
            if (above || s.attributes & Shape::Ladder || !s.box.there()) continue;
            const float w = (s.box.high[0] - s.box.low[0]) / (float)(of.high[0] - of.low[0]), h = (s.box.high[1] - s.box.low[1]) / (float)std::max(1, of.high[1] - of.low[1]);
            if (w < 0.03f || (w < 0.12f && h > 0.5f)) plain.moves[i] = true;
        }
        Ground g = above ? ground_from_above(plain) : side_view(plain, of.depth, fate);
        float left = (float)of.low[0] * kSmaller;
        const float wide = (float)(of.high[0] - of.low[0]) * kSmaller, top = (float)(above ? of.low[2] : -of.high[1]) * kSmaller, high = std::max(1.0f, (float)(above ? of.high[2] - of.low[2] : of.high[1] - of.low[1]) * kSmaller);
        const float stretch = r.h / high / (r.w / wide);
        Ground in;
        for (size_t i = 0; i < g.kinds.size(); i++) {
            if (g.kinds[i] == Obstacle) continue;  // walls
            float f[9];
            std::copy_n(&g.floor[9 * i], 9, f);
            const float y = (f[2] + f[5] + f[8]) / 3, x = (f[0] + f[3] + f[6]) / 3;
            if (y < top - 2 || y > top + high + 2 || x < left - 5 || x > left + wide + 5) continue;  // another part of the room
            if (std::max({f[0], f[3], f[6]}) - std::min({f[0], f[3], f[6]}) > 0.85f * wide && std::max({f[2], f[5], f[8]}) - std::min({f[2], f[5], f[8]}) > 0.6f * high) continue;  // a wall behind all of it
            for (int c = 2; c < 9; c += 3) f[c] = top + (f[c] - top) * stretch;
            in.add(f, g.kinds[i]);
        }
        if (in.kinds.empty()) return;
        // A room whose walls fill all of it shows nothing by them
        int full = 0;
        constexpr int kTries = 12;
        for (int i = 0; i < kTries * kTries; i++) full += in.near(left + wide * ((float)(i % kTries) + 0.5f) / kTries, top + high * stretch * ((float)(i / kTries) + 0.5f) / kTries);
        if (full > 0.8f * kTries * kTries) return;
        if (of.what & ChapterRoom::Turned) turn_round(in, false), left = -left - wide;
        const RoomPlan plan = small_plan(in, {left, top, wide, high * stretch}, tones, r.w, r.h, unit);
        to.clip(to.mask(rounded(r, 7 * unit)));
        to.image(*plan.image, r.x, r.y, r.w, r.h);
        to.unclip();
    }

    std::shared_ptr<const Drawn> draw(const Key& k) {
        auto out = std::make_shared<Drawn>();
        out->key = k;
        std::erase_if(rooms, [&page = chapter_page(k.page)](const auto& one) { return !std::ranges::binary_search(page, one.first); });
        Raster to((int)k.w, (int)k.h);
        const Frame f = frame(k);
        for (const int room : k.open) {
            const Rect r = f.of(room);
            const bool here = room == k.room;
            const Outline shape = rounded(r, 7 * k.unit);
            if (here) to.fill(to.mask(shape, 6.5f * k.unit), kHalo);
            to.fill(to.mask(shape, (here ? 3.5f : 2) * k.unit), here ? k.tones[2] : mix(k.tones[2], kPaper, 0.35f));
            to.fill(to.mask(shape), here ? kHalo : mix(kPaper, 0xFFFFFF, 0.55f));
            ground(to, room, r, {mix(k.tones[0], kPaper, 0.35f), mix(k.tones[1], kPaper, 0.25f), mix(k.tones[2], kPaper, 0.35f)}, k.unit);
        }
        for (size_t i = 0; i < std::size(kLinks); i++) {
            const ChapterLink& l = kLinks[i];
            if (!k.links[i]) continue;
            if (l.what & ChapterLink::Line) way(to, l, line_of(f, l), k.unit);
        }
        for (const Mouth& m : mouths_of(k, f)) mouth(to, kLinks[m.link].kind, m.at, k.unit);
        out->image = to.take();
        return out;
    }

    struct Shown { ImagePtr image; float x, up, tall; int count; std::string name; };
    std::vector<Shown> signs_of(int room, float wide, float high, uint32_t signs) {  // of the room, in units of the design
        std::vector<Shown> all;
        for (const ChapterMark& m : kMarks) {
            if (m.room != room || !is_there(m, now) || !shown(m, now, spoilers) || !(signs >> (int)kind_of(m) & 1)) continue;
            std::string what = m.figure[0] ? m.figure : std::to_string((int)m.sign);
            ImagePtr image = m.figure[0] ? person(m.figure) : sign(m.sign);
            if (m.kind == ChapterMark::Key && m.item && item)  // a key or what somebody waits for looks as it does in the bag
                if (const ImagePtr own = item(m.item)) {
                    auto& [from, with] = things[m.item];
                    if (from != own) {
                        from = own;
                        work.run([this, own, which = (int)m.item]() -> std::function<void()> {
                            return [this, own, which, with = rimmed(own, (float)own->h / 22)] {
                                if (things[which].first == own) things[which].second = with, whole = false;
                            };
                        });
                    }
                    image = with, what = "item" + std::to_string(m.item);
                } else whole = false;
            whole &= image != nullptr;
            if (!image) continue;
            const float x = m.at < 0 ? 0.5f : (float)m.at / 100, up = (float)m.up / 100;
            // Several of a kind are one sign with a number: these rooms are small here, the room's own map has each.
            if (const auto same = std::ranges::find_if(all, [&](const Shown& o) { return o.name == what && std::fabs(o.up - up) * high < 45 && std::fabs(o.x - x) * wide < 45; }); same != all.end()) same->x = (same->x * (float)same->count + x * (float)m.count) / (float)(same->count + m.count), same->up = std::min(same->up, up), same->count += m.count;
            else all.push_back({image, x, up, even(*image), m.count, what});
        }
        if (spoilers == 1 && chapter_hides(room, now, 1))
            if (const ImagePtr hint = sign(art::Sign::Hint)) all.push_back({hint, 0.5f, 0, 1, 1, std::to_string((int)art::Sign::Hint)});
            else whole = false;
        return all;
    }

    // Something that is put on the picture near the place that it belongs to, where nothing else is covered
    struct Item {
        ImagePtr image;
        std::string text;
        float x, y, w, h;  // where its middle belongs, and how large it is
        int count, room;
        std::string number;  // of a room, and `text` is this with its name: what is left where that finds no place
        bool own = false;
        int mouth = -1, also = -1;  // of what stands at a door: which of Under::mouths, and the last of those beside it that lead there too
        bool operator==(const Item&) const = default;
    };
    struct Under {  // what is there already
        Rect field;
        std::vector<Rect> rooms, lines;
        std::vector<Mouth> mouths;
    };
    // All of it but the player: made on the thread, and then it stays as it is
    struct Placed {
        Key key;
        std::shared_ptr<const Drawn> drawn;
        std::vector<Rect> rooms;    // by place in key.open
        std::vector<Item> wanted;   // first the `plates`, what is written, then the signs
        size_t plates = 0;
        float number = 0;           // how high a number is
        std::string told;           // what is on it, in words (tools)
        std::vector<Rect> put;      // of each that is wanted
        std::vector<int> fits;      // by room: which of kSigns
        std::vector<bool> brief;    // of each that is written: the number alone
        Under under;

        int index(int room) const { return (int)(std::ranges::lower_bound(key.open, room) - key.open.begin()); }
        bool shortens(size_t i, const std::vector<bool>& in) const { return i < plates && !in[i] && !wanted[i].number.empty() && wanted[i].number != wanted[i].text; }
        Item sized(size_t i, const std::vector<bool>& in, int less = 0) const {
            Item one = wanted[i];
            if (i < plates) {
                if (in[i]) one.text = one.number, one.h = number, one.w = wide_of(one.text, number);
                return one;
            }
            const float tall = kSigns[std::min((size_t)(fits[(size_t)index(one.room)] + less), std::size(kSigns) - 1)];
            one.w *= tall, one.h *= tall, one.y -= one.h / 2 + 2 * key.unit;
            return one;
        }
        void place();
    };
    struct Asked {  // what it is made from
        int room = -1, spoilers = 0, story = 0;
        float w = 0, h = 0, unit = 0;
        Tones tones{};
        uint32_t signs = 0;
        std::array<uint32_t, sizeof State::flags / 4> flags{};
        std::array<uint32_t, 2> treasure_maps{};
        uint64_t found = 0;
        bool operator==(const Asked&) const = default;
    };
    Asked asked;
    bool whole = false;  // no picture and no name was missing then
    std::shared_ptr<const Placed> wants, placed;  // the last one that was ordered, and the one that is seen
    std::shared_ptr<Placed> want(const Key& k, uint32_t signs);
    Work work{"chapter map"};  // the last one: its thread ends before anything else goes

    static Rect spot(const Item& i, const Under& g, int own, const std::vector<Rect>& taken, const Rect* head, float unit, float& cost);
};

// The nearest place where it covers nothing: in its own room, else beside it, and never on another room or sign if there is any other place
Rect ChapterMap::Page::spot(const Item& i, const Under& g, int own, const std::vector<Rect>& taken, const Rect* head, float unit, float& cost) {
    constexpr int kFar = 40;
    struct Step { float x, y, far; };
    static const std::vector<Step> steps = [] {
        std::vector<Step> all;
        for (int y = -kFar; y <= kFar; y++)
            for (int x = -kFar; x <= kFar; x++) all.push_back({5 * (float)x, 5 * (float)y, 5 * std::hypot((float)x, (float)y)});
        std::ranges::stable_sort(all, {}, &Step::far);
        return all;
    }();
    const auto both = [](const Rect& a, const Rect& b, float gap) { return std::min(a.right(), b.right()) + gap > std::max(a.x, b.x) && std::min(a.bottom(), b.bottom()) + gap > std::max(a.y, b.y); };
    const float gap = kApart * unit;
    const Rect& room = g.rooms[(size_t)own];
    // what it wants may be over the edge
    const float mid_x = std::clamp(i.x, std::min(room.x + i.w / 2 + gap, room.x + room.w / 2), std::max(room.right() - i.w / 2 - gap, room.x + room.w / 2)), mid_y = std::clamp(i.y, std::min(room.y + i.h / 2 + gap, room.y + room.h / 2), std::max(room.bottom() - i.h / 2 - gap / 2, room.y + room.h / 2));
    Rect best{std::clamp(mid_x - i.w / 2, 0.0f, std::max(0.0f, g.field.w - i.w)), std::clamp(mid_y - i.h / 2, 0.0f, std::max(0.0f, g.field.h - i.h)), i.w, i.h};
    cost = 9000;
    for (const Step& s : steps) {
        if (s.far >= cost) break;
        const Rect r{mid_x + s.x * unit - i.w / 2, mid_y + s.y * unit - i.h / 2, i.w, i.h};
        if (r.x < 0 || r.y < 0 || r.right() > g.field.w || r.bottom() > g.field.h) continue;
        float c = s.far;
        if (r.x < room.x - gap || r.y < room.y - gap || r.right() > room.right() + gap || r.bottom() > room.bottom() + gap) {
            const float in = std::max(0.0f, std::min(r.right(), room.right()) - std::max(r.x, room.x)) * std::max(0.0f, std::min(r.bottom(), room.bottom()) - std::max(r.y, room.y)) / (r.w * r.h);
            c += i.image ? 400 - 320 * in : in > 0 ? 40 : 60;
        }
        for (size_t k = 0; k < g.rooms.size() && c < cost; k++) c += (int)k != own && both(r, g.rooms[k], 0) ? 300 : 0;
        for (const Rect& o : taken) if (c < cost) c += both(r, o, gap) ? 5000 : 0;
        if (i.own && !both(r, room, 4 * gap) && !(head && both(*head, room, 0) && both(r, *head, 4 * gap))) c += 300;  // it would seem to be that of another one
        if (i.own && r.y > room.y + room.h / 2) c += r.bottom() > room.bottom() + gap ? 150 : 30;  // there it would seem to be that of what is below
        if (head && !i.image && both(r, *head, gap)) c += 1500;
        if (head && i.image && both(r, *head, 0)) c += 60 + 400 * (std::min(r.right(), head->right()) - std::max(r.x, head->x)) * (std::min(r.bottom(), head->bottom()) - std::max(r.y, head->y)) / (r.w * r.h);  // rather half behind the player than in another place
        for (size_t k = 0; k < g.mouths.size() && c < cost; k++) {
            const Mouth& m = g.mouths[k];
            if (m.same != (int)k) continue;
            if (i.mouth == (int)k && both(r, m.at, 0)) c += 30 + 350 * (std::min(r.right(), m.at.right()) - std::max(r.x, m.at.x)) * (std::min(r.bottom(), m.at.bottom()) - std::max(r.y, m.at.y)) / (m.at.w * m.at.h);  // a little of its own door it may cover
            else if (both(r, m.at, 0)) c += !i.image ? 250 : head && both(*head, m.at, 0) ? 0 : 150;
            else if (i.mouth < 0 && m.room == i.room && !(kLinks[m.link].what & ChapterLink::Line) && both(r, {m.at.x, m.at.y - 24 * unit, m.at.w, 24 * unit}, 0)) c += 90;  // the door's own number stands there
            if (i.mouth >= 0 && (int)k != i.mouth && (int)k != i.also && away(r, m.at) <= away(r, g.mouths[(size_t)i.mouth].at) + 0.5f * unit) c += m.room == i.room ? 500 : both(r, room, 8 * unit) ? 0 : 150;  // it would seem to be that of the other door
            // A sign stays on its side of each door of its floor
            if (i.image && m.room == i.room && i.y - i.h < m.at.bottom() && i.y + i.h > m.at.y && std::fabs(i.x - m.own) > 3 * unit && (i.x < m.own) != (r.x + r.w / 2 < m.at.x + m.at.w / 2)) c += 60;
        }
        for (const Rect& o : g.lines) if (c < cost) c += both(r, o, 0) ? 25 : 0;
        if (c < cost) cost = c, best = r;
    }
    return best;
}

ChapterMap::ChapterMap(std::function<bool(const std::string&, std::vector<uint8_t>&)> file, std::function<ImagePtr(art::Sign)> sign, std::function<ImagePtr(const std::string&)> person, Words words, std::function<ImagePtr(int)> item) : page_(std::make_unique<Page>()) {
    page_->file = std::move(file), page_->sign = std::move(sign), page_->person = std::move(person), page_->words = std::move(words), page_->item = std::move(item);
}
ChapterMap::~ChapterMap() = default;
void ChapterMap::finish() { page_->work.finish(); }

// What is wanted on the page, on the app's thread, where the names and the pictures are
std::shared_ptr<ChapterMap::Page::Placed> ChapterMap::Page::want(const Key& k, uint32_t signs) {
    auto out = std::make_shared<Placed>();
    Placed& p = *out;
    p.key = k, whole = true;
    const float unit = k.unit;
    const Frame f = frame(k);
    const auto name_of = [&](const char* key) {
        if (!words) return std::string(key);
        std::string name = words(key);
        if (name == kNameless) return std::string();
        whole &= !name.empty();
        return name;
    };
    for (const int one : k.open) p.rooms.push_back(f.of(one));
    // As large as the rooms leave space for
    std::vector<float> highs;
    for (const Rect& one : p.rooms) highs.push_back(one.h);
    std::ranges::nth_element(highs, highs.begin() + (long)highs.size() / 2);
    const float least = kLabelLeast * unit;
    p.number = std::clamp(0.35f * highs[highs.size() / 2], least, kNumberMost * unit);
    // The names of rooms first, then their numbers, then those of the doors, then the signs
    std::vector<Item> doors;
    const std::vector<Mouth> mouths = mouths_of(k, f);
    for (int i = 0; i < (int)mouths.size(); i++) {
        const Mouth& m = mouths[(size_t)i];
        const ChapterLink& l = kLinks[m.link];
        if (l.what & ChapterLink::Line) continue;
        std::string text = l.a == l.b ? std::string(l.out) : l.b >= 0 ? number_of(m.at_b ? l.a : l.b, now.story) : name_of(l.out);
        if (text.empty() || std::ranges::any_of(doors, [&](const Item& o) { return o.mouth == m.same && o.text == text; })) continue;
        // Doors side by side to the same place have one plate between them
        if (const auto beside = std::ranges::find_if(doors, [&](const Item& o) { const Rect& r = mouths[(size_t)o.mouth].at; return o.room == m.room && o.text == text && std::fabs(r.y - m.at.y) < 6 * unit && std::max(r.x, m.at.x) - std::min(r.right(), m.at.right()) < 4 * unit; }); beside != doors.end()) {
            beside->x = (beside->x + m.at.x + m.at.w / 2) / 2, beside->also = m.same;
            continue;
        }
        if (const auto one = std::ranges::find_if(doors, [&](const Item& o) { return o.mouth == m.same; }); one != doors.end()) {  // a pipe that is moved leads now here, now there
            if (one->text.find(text) == std::string::npos) one->text += '/' + text, one->w = wide_of(one->text, p.number);
            continue;
        }
        const float wide = wide_of(text, p.number);
        doors.push_back({nullptr, std::move(text), m.at.x + m.at.w / 2, m.at.y - p.number / 2 - kApart * unit, wide, p.number, 1, m.room, {}, false, m.same});
    }
    size_t names = 0;  // these are the widest and have the least choice
    for (size_t i = 0; i < p.rooms.size(); i++) {
        const int one = k.open[i];
        const std::string name = !kRooms[one].title[0] ? std::string() : name_of(kRooms[one].title);
        std::string figure = number_of(one, now.story);
        // The letter of a place with a name is only for the doors that it stands at
        if (!name.empty() && !figure.empty() && figure[0] >= 'A' && std::ranges::none_of(doors, [&](const Item& o) { return o.text == figure; })) figure.clear();
        if (figure.empty() && name.empty()) continue;
        const std::string text = figure.empty() ? name : name.empty() ? figure : figure + "  " + name;
        const float tall = name.empty() ? p.number : in_town(one) ? std::clamp(0.38f * p.rooms[i].h, least, kLabelMost * unit) : least;
        p.wanted.insert(name.empty() ? p.wanted.end() : p.wanted.begin() + (long)names++, {nullptr, text, p.rooms[i].x, p.rooms[i].y, wide_of(text, tall), tall, 1, one, figure, true});
    }
    std::ranges::move(doors, std::back_inserter(p.wanted));
    p.plates = p.wanted.size();
    for (size_t i = 0; i < p.rooms.size(); i++) {
        const int one = k.open[i];
        const Rect& c = p.rooms[i];
        p.told += std::string(" ") + kRooms[one].name + (one == k.room ? "!" : "") + (number_of(one, now.story)[0] ? std::string("#") + number_of(one, now.story) : "") + ":";
        for (const Shown& s : signs_of(one, c.w / unit, c.h / unit, signs)) {
            const float high = s.tall * unit;  // of a sign one unit high, until it is known how high they get
            p.wanted.push_back({s.image, {}, c.x + s.x * c.w, c.bottom() - s.up * c.h, high * (float)s.image->w / (float)s.image->h, high, s.count, one, {}});
            p.told += s.name + (s.count > 1 ? "*" + std::to_string(s.count) : "") + ",";
        }
    }
    return out;
}

constexpr float kNoPlace = 340;  // there it would stand on another room or away from its own

void ChapterMap::Page::Placed::place() {
    const Frame f = frame(key);
    const float unit = key.unit;
    brief.assign(plates, false), fits.assign(rooms.size(), 0);
    under = {{0, 0, key.w, key.h}, rooms, {}, mouths_of(key, f)};
    for (size_t i = 0; i < std::size(kLinks); i++) {
        if (!key.links[i]) continue;
        if (!(kLinks[i].what & ChapterLink::Line)) continue;
        const std::vector<Spot> line = line_of(f, kLinks[i]);
        const float half = 7 * unit;
        for (size_t k = 0; k + 1 < line.size(); k++) under.lines.push_back({std::min(line[k].x, line[k + 1].x) - half, std::min(line[k].y, line[k + 1].y) - half, std::fabs(line[k].x - line[k + 1].x) + 2 * half, std::fabs(line[k].y - line[k + 1].y) + 2 * half});
    }
    float cost = 0;
    put.assign(wanted.size(), {});
    std::vector<Rect> taken;
    const auto plate = [&](size_t i) {
        const int own = index(wanted[i].room);
        put[i] = spot(wanted[i], under, own, taken, nullptr, unit, cost);
        if (cost >= kNoPlace && shortens(i, brief)) brief[i] = true, put[i] = spot(sized(i, brief), under, own, taken, nullptr, unit, cost);
        taken.push_back(put[i]);
    };
    const auto wordy = [&](size_t i) { return wanted[i].w > 3 * wanted[i].h; };
    // Whose the rooms are first, then what is in them, and last the numbers of the doors: these can stand outside over their door. With many doors that is too far away for some
    const auto many = [&](size_t i) { return std::ranges::count_if(wanted, [&](const Item& o) { return o.mouth >= 0 && o.room == wanted[i].room; }) > 2 || std::ranges::count_if(under.mouths, [&](const Mouth& m) { return m.room == wanted[i].room; }) > 3; };
    const auto first = [&](bool doors) {
        taken.clear(), brief.assign(plates, false);
        for (const bool now : {doors, !doors})
            for (size_t i = 0; i < plates; i++) if (now ? wanted[i].mouth >= 0 && many(i) : wanted[i].mouth < 0) plate(i);
        return std::ranges::count(brief, true);
    };
    // Where a name finds no space then, the names go before the numbers
    if (const auto lost = first(true); lost && first(false) >= lost) first(true);
    for (size_t i = 0; i < plates; i++) if (wanted[i].mouth >= 0 && !many(i) && wordy(i)) plate(i);
    for (size_t i = plates; i < wanted.size();) {
        size_t to = i;
        while (to < wanted.size() && wanted[to].room == wanted[i].room) to++;
        const int own = index(wanted[i].room);
        int& fit = fits[(size_t)own];
        const size_t before = taken.size();
        for (fit = 0;; fit++) {
            bool good = true;
            for (size_t k = i; k < to; k++) taken.push_back(put[k] = spot(sized(k, brief), under, own, taken, nullptr, unit, cost)), good &= cost < 40;
            if (good || fit + 1 == (int)std::size(kSigns)) break;
            taken.resize(before);
        }
        i = to;
    }
    for (size_t i = 0; i < plates; i++) if (wanted[i].mouth >= 0 && !many(i) && !wordy(i)) plate(i);
}

std::vector<Sprite> ChapterMap::show(const char* name, const State& s, const Tones& tones, float w, float h, float unit, int spoilers, uint32_t signs) {
    Page& p = *page_;
    p.work.take();
    if (chapter_page(chapter_room(name)).empty()) return p.asked = {}, p.wants = p.placed = nullptr, std::vector<Sprite>();
    if (s.in_room() && !strcmp(s.room, name)) p.now = s, p.spoilers = spoilers;
    if (!p.now.in_room()) return {};
    const int room = chapter_room(name, p.now.place);
    Page::Asked asked{room, p.spoilers, p.now.story, w, h, unit, tones, signs, {}, {}, p.now.found};
    std::ranges::copy(p.now.flags, asked.flags.begin()), std::ranges::copy(p.now.maps_owned, asked.treasure_maps.begin());
    if (asked != p.asked || !p.whole) {
        p.asked = asked;
        Page::Key k{chapter_page(room)[0], room, w, h, unit, tones, chapter_open(room, p.now, p.spoilers), {}};
        k.links.resize(std::size(kLinks));
        const auto seen = [&](int one) { return one < 0 || std::ranges::binary_search(k.open, one); };
        for (size_t i = 0; i < std::size(kLinks); i++) k.links[i] = open(kLinks[i], p.now, p.spoilers) && seen(kLinks[i].a) && seen(kLinks[i].b);
        const std::shared_ptr<Page::Placed> next = p.want(k, signs);
        if (!p.wants || p.wants->key != next->key || p.wants->wanted != next->wanted) {
            p.wants = next;
            p.work.run([&p, next]() -> std::function<void()> {
                if (!p.last || p.last->key != next->key) p.last = p.draw(next->key);
                next->drawn = p.last;
                next->place();
                return [&p, next] { if (next == p.wants) p.placed = next; };
            });
        }
    }
    // Until the new one is there the old one stays, if it is the same part of the story in the same size.
    if (!p.placed || p.placed->key.page != chapter_page(room)[0] || p.placed->key.w != w || p.placed->key.h != h) return {};
    const Page::Placed& there = *p.placed;
    std::vector<Sprite> out{{there.drawn->image, 0, 0, w, h}};
    std::vector<Rect> at = there.put;
    std::vector<bool> brief = there.brief;
    p.told = there.told;
    // The player stands where they are in the game; what is there makes room
    if (const ImagePtr head = p.sign((art::Sign)((int)art::Sign::Mario + std::min<int>(p.now.character, 3)))) {
        const ChapterRoom& r = kRooms[room];
        const Rect c = Page::frame(there.key).of(room);
        const bool above = r.what & ChapterRoom::Above;
        const auto part = [&](int axis) { return std::clamp((p.now.place[axis] - (float)r.low[axis]) / std::max(1.0f, (float)(r.high[axis] - r.low[axis])), 0.0f, 1.0f); };
        const bool behind = r.what & ChapterRoom::Turned && (p.now.turned || (p.now.deep && p.now.place[2] < 0));  // the front of such a room is seen as any other
        const float x = behind ? 1 - part(0) : part(0), up = above ? 1 - part(2) : part(1);
        const float tall = std::clamp(0.6f * c.h, kHeadLeast * unit, kHeadMost * unit) * even(*head), wide = tall * (float)head->w / (float)head->h;
        const Rect me{std::clamp(c.x + x * c.w - wide / 2, 0.0f, w - wide), std::clamp(c.bottom() - up * c.h - tall, 0.0f, h - tall), wide, tall};
        for (size_t i = 0; i < at.size(); i++) {
            if (std::min(at[i].right(), me.right()) + kApart * unit <= std::max(at[i].x, me.x) || std::min(at[i].bottom(), me.bottom()) + kApart * unit <= std::max(at[i].y, me.y)) continue;
            std::vector<Rect> others = at;
            others.erase(others.begin() + (long)i);
            float cost = 0;
            at[i] = Page::spot(there.sized(i, brief), there.under, there.index(there.wanted[i].room), others, &me, unit, cost);
            for (int less = 1; i >= there.plates && cost >= 60 && less < (int)std::size(kSigns); less++) {
                float other = 0;
                if (const Rect smaller = Page::spot(there.sized(i, brief, less), there.under, there.index(there.wanted[i].room), others, &me, unit, other); other < cost) cost = other, at[i] = smaller;
            }
            if (cost >= kNoPlace && there.shortens(i, brief)) brief[i] = true, at[i] = Page::spot(there.sized(i, brief), there.under, there.index(there.wanted[i].room), others, &me, unit, cost);
        }
        out.push_back({head, me.x, me.y, me.w, me.h});
        p.told += " head " + std::to_string((int)std::lround(100 * x)) + " " + std::to_string((int)std::lround(100 * up)) + ",";
    }
    for (size_t i = 0; i < at.size(); i++) {
        const Page::Item one = there.sized(i, brief);
        out.push_back({one.image, at[i].x, at[i].y, at[i].w, at[i].h, 1, one.count, one.text, one.own});
        if (i < there.plates && brief[i]) p.told += " unnamed:" + there.wanted[i].text;
        if (one.mouth >= 0 && std::ranges::any_of(there.under.mouths, [&](const Page::Mouth& m) { return m.room == one.room && m.same != one.mouth && m.same != one.also && away(at[i], m.at) + 2 * unit < away(at[i], there.under.mouths[(size_t)one.mouth].at) && std::ranges::none_of(there.wanted, [&](const Page::Item& o) { return o.mouth == m.same && o.text == one.text; }); }))
            p.told += std::string(" astray:") + kRooms[one.room].name + ">" + one.text;
        if (one.mouth >= 0 && gap_between(at[i], there.under.mouths[(size_t)one.mouth].at) > 30 * unit) p.told += std::string(" far:") + kRooms[one.room].name + ">" + one.text;
        if (one.image && gap_between(at[i], there.rooms[(size_t)there.index(one.room)]) > 0) p.told += std::string(" outside:") + kRooms[one.room].name;
    }
    return out;
}

std::string ChapterMap::describe() const {
    const Page& p = *page_;
    if (!p.placed) return "no chapter";
    const Page::Key& k = p.placed->key;
    std::string out = std::string(kRooms[k.page].name) + " at " + kRooms[k.room].name + " rooms " + std::to_string(k.open.size()) + " of " + std::to_string(chapter_page(k.page).size()) + " ways " + std::to_string(std::ranges::count(k.links, true)) + p.told;
    constexpr const char* kKinds[] = {"door", "pipe", "lift", "steps", "hole", "path", "warp"};
    for (size_t i = 0; i < k.links.size(); i++)
        if (k.links[i]) out += std::string(" ") + kKinds[kLinks[i].kind] + "(" + kRooms[kLinks[i].a].name + ">" + (kLinks[i].b < 0 ? "out" : kRooms[kLinks[i].b].name) + (kLinks[i].what & ChapterLink::Line ? ")" : " by number)");
    return out;
}

}  // namespace hud
