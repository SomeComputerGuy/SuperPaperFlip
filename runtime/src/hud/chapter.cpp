// SPDX-License-Identifier: MPL-2.0
#include "chapter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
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
constexpr float kPi = 3.14159265f;
constexpr uint32_t kHalo = 0xFFFAEB;
constexpr float kWidest = 190, kHighest = 150;  // of the page's own measure, in units of the design
constexpr float kMargin = 12, kSignMost = 48, kSignLeast = 26, kLabelMost = 34, kLabelLeast = 24, kHeadMost = 58, kApart = 5;

const std::map<int, std::vector<int>>& pages() {
    static const auto all = [] {
        std::map<int, std::vector<int>> to;
        for (int i = 0; i < kRoomCount; i++)
            if (kRooms[i].page >= 0) to[kRooms[i].page].push_back(i);
        return to;
    }();
    return all;
}

// A hidden way for which the game keeps no note of its own is shown only to who wants to see everything.
bool open(const ChapterLink& l, const State& s, int spoilers) {
    if (l.what & ChapterLink::Secret && l.from < 0 && l.flag < 0 && spoilers < kSpoilers - 1) return false;
    return !(l.from >= 0 && s.story >= l.from && s.story <= l.to) && (l.flag < 0 || s.flag((uint32_t)l.flag));
}
Rect around(const std::vector<int>& rooms) {
    float left = kMost, low = kMost, right = kLeast, high = kLeast;
    for (const int i : rooms) {
        const ChapterRoom& r = kRooms[i];
        left = std::min(left, r.x), low = std::min(low, r.y), right = std::max(right, r.x + r.w), high = std::max(high, r.y + r.h);
    }
    return {left, low, right - left, high - low};
}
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
    const auto along = [&](float step, auto&& each) {  // at even distances, from the middle of the first step
        float all = 0, done = 0;
        for (size_t i = 0; i + 1 < line.size(); i++) all += between(line[i], line[i + 1]);
        const int n = std::max(1, (int)(all / (step * u)));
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
            });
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
// One that leads to another page is drawn as its own end: a pipe's lip, a door
void way_out(Raster& to, const ChapterLink& l, const Spot& p, float u) {
    Outline frame, leaf;
    if (l.kind == ChapterLink::Pipe) {
        box(frame, p.x - 9 * u, p.y - 20 * u, 18 * u, 20 * u), box(frame, p.x - 12 * u, p.y - 24 * u, 24 * u, 10 * u);
        box(leaf, p.x - 7 * u, p.y - 18 * u, 14 * u, 17 * u), box(leaf, p.x - 10 * u, p.y - 22 * u, 20 * u, 6 * u);
        to.fill(to.mask(frame), kPipeDark), to.fill(to.mask(leaf), kPipeGreen);
    } else if (l.kind == ChapterLink::Door) {
        box(frame, p.x - 9 * u, p.y - 26 * u, 18 * u, 26 * u), box(leaf, p.x - 6 * u, p.y - 23 * u, 12 * u, 23 * u);
        to.fill(to.mask(frame), kDoorDark), to.fill(to.mask(leaf), kDoorLight);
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
std::string chapter_title(const char* room, const float (&place)[3]) {
    const int here = chapter_room(room, place);
    return here >= 0 && !strncmp(kRooms[here].label, "place_", 6) ? kRooms[here].label : "";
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

std::string chapter_label(const char* room, const float (&place)[3], const char* to) {
    const int here = chapter_room(room, place), there = chapter_room(to);
    if (here < 0 || there < 0 || chapter_title(room, place).empty()) return {};
    constexpr const char* kChapters[] = {"he", "mi", "ta", "sp", "gn", "wa", "an", "ls"};
    for (int i = 0; i < 8; i++)
        if (!strncmp(to, kChapters[i], 2)) return std::to_string(i + 1);
    // Of a room with parts the one that the way from this part goes to
    for (const ChapterLink& l : kLinks) {
        if (l.b < 0) continue;
        if (l.a == here && !strcmp(kRooms[l.b].name, to)) return kRooms[l.b].label;
        if (l.b == here && !strcmp(kRooms[l.a].name, to)) return kRooms[l.a].label;
    }
    return kRooms[there].label;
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
    Key asked;
    std::shared_ptr<const Drawn> drawn;
    int spoilers = 0;
    State now{};
    std::string told;  // what is on it, in words (tools)

    // of the thread's own
    std::map<int, std::shared_ptr<const Live>> rooms;
    Work work{"chapter map"};  // the last one: its thread ends before anything else goes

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
        const Rect all = around(k.open);
        const float m = kMargin * k.unit;
        float across = std::min((k.w - 2 * m) / all.w, kWidest * k.unit), up = std::min((k.h - 2 * m) / all.h, kHighest * k.unit);
        across = std::min(across, 3 * up), up = std::min(up, 1.8f * across);
        return {k.w / 2 - (all.x + all.w / 2) * across, k.h / 2 + (all.y + all.h / 2) * up, across, up};
    }

    static std::vector<Spot> line_of(const Frame& f, const ChapterLink& l) {
        const Spot a = f.at(l.ax, l.ay), b = f.at(l.bx, l.by);
        if (l.bend == 1) return {a, f.at(l.at, l.ay), f.at(l.at, l.by), b};
        if (l.bend == 2) return {a, f.at(l.ax, l.at), f.at(l.bx, l.at), b};
        return {a, b};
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
        Ground g = above ? ground_from_above(*live) : side_view(*live, of.depth, fate);
        float left = (float)of.low[0] * kSmaller;
        const float wide = (float)(of.high[0] - of.low[0]) * kSmaller, top = (float)(above ? of.low[2] : -of.high[1]) * kSmaller, high = std::max(1.0f, (float)(above ? of.high[2] - of.low[2] : of.high[1] - of.low[1]) * kSmaller);
        const float stretch = r.h / high / (r.w / wide);
        Ground in;
        for (size_t i = 0; i < g.kinds.size(); i++) {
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
            const Spot a = f.at(l.ax, l.ay), b = f.at(l.bx, l.by);
            if (l.b < 0) {
                way_out(to, l, {a.x, std::max(a.y, f.of(l.a).y + 28 * k.unit)}, k.unit);  // inside of its room
                continue;
            }
            way(to, l, line_of(f, l), k.unit);
        }
        out->image = to.take();
        return out;
    }

    struct Shown { ImagePtr image; float x, tall; int count; std::string name; };
    std::vector<Shown> signs_of(int room, uint32_t signs) {
        std::vector<Shown> all;
        for (const ChapterMark& m : kMarks) {
            if (m.room != room || !is_there(m, now) || !shown(m, now, spoilers) || !(signs >> (int)kind_of(m) & 1)) continue;
            std::string what = m.figure[0] ? m.figure : std::to_string((int)m.sign);
            ImagePtr image = m.figure[0] ? person(m.figure) : sign(m.sign);
            if (m.kind == ChapterMark::Key && m.item && item)  // a key or what somebody waits for looks as it does in the bag
                if (const ImagePtr own = item(m.item)) {
                    auto& [from, with] = things[m.item];
                    if (from != own) from = own, with = rimmed(own, (float)own->h / 22);
                    image = with, what = "item" + std::to_string(m.item);
                }
            if (!image) continue;
            const float x = m.at < 0 ? 0.5f : (float)m.at / 100;
            // Several of a kind are one sign with a number: these rooms are small here, the room's own map has each.
            if (const auto same = std::ranges::find_if(all, [&](const Shown& o) { return o.name == what; }); same != all.end()) same->x = (same->x * (float)same->count + x * (float)m.count) / (float)(same->count + m.count), same->count += m.count;
            else all.push_back({image, x, even(*image), m.count, what});
        }
        if (spoilers == 1 && chapter_hides(room, now, 1))
            if (const ImagePtr hint = sign(art::Sign::Hint)) all.push_back({hint, 0.5f, 1, 1, std::to_string((int)art::Sign::Hint)});
        return all;
    }
};

ChapterMap::ChapterMap(std::function<bool(const std::string&, std::vector<uint8_t>&)> file, std::function<ImagePtr(art::Sign)> sign, std::function<ImagePtr(const std::string&)> person, Words words, std::function<ImagePtr(int)> item) : page_(std::make_unique<Page>()) {
    page_->file = std::move(file), page_->sign = std::move(sign), page_->person = std::move(person), page_->words = std::move(words), page_->item = std::move(item);
}
ChapterMap::~ChapterMap() = default;
void ChapterMap::finish() { page_->work.finish(); }

std::vector<Sprite> ChapterMap::show(const char* name, const State& s, const Tones& tones, float w, float h, float unit, int spoilers, uint32_t signs) {
    Page& p = *page_;
    p.work.take();
    if (chapter_page(chapter_room(name)).empty()) return p.asked = {}, p.drawn = nullptr, std::vector<Sprite>();
    if (s.in_room() && !strcmp(s.room, name)) p.now = s, p.spoilers = spoilers;
    if (!p.now.in_room()) return {};
    const int room = chapter_room(name, p.now.place);
    Page::Key k{chapter_page(room)[0], room, w, h, unit, tones, chapter_open(room, p.now, spoilers), {}};
    k.links.resize(std::size(kLinks));
    const auto seen = [&](int one) { return one < 0 || std::ranges::binary_search(k.open, one); };
    for (size_t i = 0; i < std::size(kLinks); i++) k.links[i] = open(kLinks[i], p.now, spoilers) && seen(kLinks[i].a) && seen(kLinks[i].b);
    if (k != p.asked) {
        p.asked = k;
        p.work.run([&p, k]() -> std::function<void()> {
            auto now = p.draw(k);
            return [&p, now] { if (now->key == p.asked) p.drawn = now; };
        });
    }
    // Until the new one is there the old one stays, if it is the same part of the story in the same size.
    if (!p.drawn || p.drawn->key.page != k.page || p.drawn->key.w != w || p.drawn->key.h != h) return {};
    std::vector<Sprite> out{{p.drawn->image, 0, 0, w, h}};
    p.told.clear();
    const Page::Frame f = Page::frame(p.drawn->key);
    std::vector<Rect> places, taken;  // the rooms; signs, and then names
    for (const int one : p.drawn->key.open) places.push_back(f.of(one));
    for (const int one : p.drawn->key.open) {
        const Rect c = f.of(one);
        const bool here = one == room;
        std::vector<Page::Shown> all = p.signs_of(one, signs);
        p.told += std::string(" ") + kRooms[one].name + (here ? "!" : "") + ":";
        for (const Page::Shown& i : all) p.told += i.name + (i.count > 1 ? "*" + std::to_string(i.count) : "") + ",";
        const size_t head_at = all.size();
        float head_x = std::clamp((p.now.place[0] - (float)kRooms[one].low[0]) / std::max(1.0f, (float)(kRooms[one].high[0] - kRooms[one].low[0])), 0.0f, 1.0f);
        if (kRooms[one].what & ChapterRoom::Turned) head_x = 1 - head_x;
        if (const ImagePtr head = here ? p.sign((art::Sign)((int)art::Sign::Mario + std::min<int>(p.now.character, 3))) : nullptr)
            all.push_back({head, head_x, 1.25f * even(*head), 1, "head"});
        // As large as they fit in beside each other, each as near to its true place as the others let it
        const float apart = kApart * unit, gaps = apart * (float)std::max<int>((int)all.size() - 1, 0);
        float wide = 0;
        for (const Page::Shown& i : all) wide += i.tall * (float)i.image->w / (float)i.image->h;
        const float tall = std::max(std::min({c.h * (kRooms[one].label[0] ? 0.66f : 0.9f), kSignMost * unit, wide > 0 ? (c.w - gaps) / wide : kMost}), kSignLeast * unit);  // some room above for the name
        std::vector<size_t> order(all.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        std::ranges::stable_sort(order, {}, [&](size_t i) { return all[i].x; });
        std::vector<float> x(all.size());
        const auto half = [&](size_t i) { return all[i].tall * tall * (float)all[i].image->w / (float)all[i].image->h / 2; };
        float last = c.x;
        for (const size_t i : order) x[i] = std::max(last + half(i), c.x + all[i].x * c.w), last = x[i] + half(i) + apart;
        last = std::max(c.right(), std::min(w, c.x + wide * tall + gaps));
        for (size_t n = order.size(); n-- > 0;) x[order[n]] = std::min(x[order[n]], last - half(order[n])), last = x[order[n]] - half(order[n]) - apart;
        for (size_t i = 0; i < all.size(); i++) {
            const float high = all[i].tall * tall, far = half(i) * 2;
            out.push_back({all[i].image, x[i] - half(i), i == head_at ? std::max(0.0f, c.bottom() - high) : c.bottom() - 2 * unit - high, far, high, 1, all[i].count});
            taken.push_back({x[i] - half(i), out.back().y, far, high});
        }
    }
    // The name of a place stands in it where no sign and as little as can be of a way is, or beside it where nothing is
    std::vector<std::tuple<float, size_t, std::string>> names;  // the long ones first: they have the least choice
    for (size_t i = 0; i < places.size(); i++) {
        const ChapterRoom& of = kRooms[p.drawn->key.open[i]];
        if (!of.label[0]) continue;
        std::string words = p.words ? p.words(of.label) : of.label;
        if (words.empty()) continue;  // a changed game may have no name
        names.emplace_back(-wide_of(words, 1), i, std::move(words));
    }
    std::ranges::sort(names);
    for (const auto& [length, i, words] : names) {
        const Rect& c = places[i];
        const float tall = std::clamp(0.38f * c.h, kLabelLeast * unit, kLabelMost * unit), wide = wide_of(words, tall), gap = 4 * unit;
        float least = 1;  // nothing of a sign may be covered
        Rect best;
        const auto look = [&](const Rect& r, float cost) {
            if (r.x < 0 || r.y < 0 || r.right() > w || r.bottom() > h) return;
            const auto both = [&](const Rect& o) { return std::max(0.0f, std::min(o.right(), r.right()) - std::max(o.x, r.x)) * std::max(0.0f, std::min(o.bottom(), r.bottom()) - std::max(o.y, r.y)) / (r.w * r.h); };
            for (const Rect& o : taken) cost += both(o) > 0 ? 1.0f : 0;
            for (size_t n = 0; n < places.size(); n++) cost += n != i && both(places[n]) > 0 ? 1.0f : 0;
            for (size_t n = 0; n < p.drawn->key.links.size() && cost < least; n++) {
                if (!p.drawn->key.links[n] || kLinks[n].b < 0) continue;
                const std::vector<Spot> line = Page::line_of(f, kLinks[n]);
                for (size_t k = 0; k + 1 < line.size(); k++) {
                    const float far = between(line[k], line[k + 1]);
                    for (float t = 0; t <= far; t += 6 * unit) {
                        const float x = lerp(line[k].x, line[k + 1].x, t / std::max(1.0f, far)), y = lerp(line[k].y, line[k + 1].y, t / std::max(1.0f, far));
                        if (x > r.x - 8 * unit && x < r.right() + 8 * unit && y > r.y && y < r.bottom()) cost += 0.1f;
                    }
                }
            }
            if (r.x > c.right() || r.right() < c.x) cost += 0.1f;
            if (cost < least) least = cost, best = r;
        };
        constexpr int kAcross = 12, kDown = 3;
        for (int y = 0; y <= kDown; y++)
            for (int x = 0; x <= kAcross && wide < c.w - 2 * gap; x++) look({c.x + gap + (c.w - 2 * gap - wide) * (float)x / kAcross, c.y + gap / 2 + (c.h - gap - tall) * (float)y / kDown, wide, tall}, 0.01f * (float)y + 0.002f * (float)x);
        // on its upper edge, never below it: there it would seem to be that of the next floor
        for (const float up : {0.7f, 1.1f})
            for (const float x : {c.x + gap, c.x + (c.w - wide) / 2, c.right() - gap - wide, w - gap - wide, c.x - wide * 0.3f, c.right() - wide * 0.7f}) look({x, c.y - up * tall, wide, tall}, 0.1f * up);
        for (const float y : {c.y + (c.h - tall) / 2, c.y, c.bottom() - tall}) look({c.right() + gap, y, wide, tall}, 0.2f), look({c.x - gap - wide, y, wide, tall}, 0.2f);
        if (least < 1) taken.push_back(best), out.push_back({nullptr, best.x, best.y, best.w, best.h, 1, 1, words});
        else p.told += " unnamed:" + words;
    }
    return out;
}

std::string ChapterMap::describe() const {
    const Page& p = *page_;
    if (!p.drawn) return "no chapter";
    const Page::Key& k = p.drawn->key;
    std::string out = std::string(kRooms[k.page].name) + " at " + kRooms[k.room].name + " rooms " + std::to_string(k.open.size()) + " of " + std::to_string(chapter_page(k.page).size()) + " ways " + std::to_string(std::ranges::count(k.links, true)) + p.told;
    constexpr const char* kKinds[] = {"door", "pipe", "lift", "steps", "hole", "path", "warp"};
    for (size_t i = 0; i < k.links.size(); i++)
        if (k.links[i]) out += std::string(" ") + kKinds[kLinks[i].kind] + "(" + kRooms[kLinks[i].a].name + ">" + (kLinks[i].b < 0 ? "out" : kRooms[kLinks[i].b].name) + ")";
    return out;
}

}  // namespace hud
