// SPDX-License-Identifier: MPL-2.0
#include "chapter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <string_view>
#include <tuple>

#include "rooms.h"
#include "side_view.h"
#include "work.h"

namespace hud {

namespace {

#include "chapters.inc"

constexpr int kRoomCount = (int)std::size(kRooms);
constexpr float kWidest = 300, kHighest = 200;  // of a room's place
constexpr float kPi = 3.14159265f;
constexpr uint32_t kHalo = 0xFFFAEB;

// Flipside and Flopside have a page each, and so has each part of the story; "" : no page of rooms
std::string page_of(std::string_view room) {
    if (room.starts_with("wa") || room.starts_with("dan")) return "";
    if (room.starts_with("mac")) return room >= "mac_11" && room < "mac_30" ? "mac1" : "mac0";
    return std::string(room.substr(0, 3));
}

const std::map<std::string, std::vector<int>>& pages() {
    static const auto all = [] {
        std::map<std::string, std::vector<int>> to;
        for (int i = 0; i < kRoomCount; i++)
            if (const std::string page = page_of(kRooms[i].name); !page.empty()) to[page].push_back(i);
        return to;
    }();
    return all;
}

bool open(const ChapterLink& l, const State& s) { return !(l.from >= 0 && s.story >= l.from && s.story <= l.to) && (l.flag < 0 || s.flag((uint32_t)l.flag)); }

bool is_there(const ChapterMark& m, const State& s) {
    return s.story >= m.from && s.story <= m.to && !(m.done >= 0 && s.flag((uint32_t)m.done)) && (m.needs < 0 || s.flag((uint32_t)m.needs));
}
// The map in the bag shows a treasure's place itself
bool shown(const ChapterMark& m, const State& s, int spoilers) {
    const int map = m.item - 234;
    return m.spoiler <= spoilers || (m.kind == ChapterMark::Treasure && map >= 0 && map < 64 && s.maps_owned[map / 32] >> map % 32 & 1);
}
art::Sign sign_of(ChapterMark::Kind kind) {
    using enum ChapterMark::Kind;
    switch (kind) {
        case Shop: return art::Sign::Shop;
        case Person: return art::Sign::People;
        case Chest: case Item: case Card: case Key: case Treasure: return art::Sign::Things;
        case Save: case Heal: return art::Sign::Save;
        default: return art::Sign::Places;
    }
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

struct Small {  // the map of one room
    ImagePtr image;
    RoomPlan plan;
};

// From the middle of a room's picture towards `to`: where the last of it is
std::pair<float, float> end_of(const Image& i, float x, float y, float to_x, float to_y, float unit) {
    const float far = std::hypot(to_x - x, to_y - y), dx = (to_x - x) / far, dy = (to_y - y) / far;
    float last = 0;
    for (float t = 0; t < std::min(far, (float)(i.w + i.h)); t++) {
        const int px = (int)((float)i.w / 2 + dx * t), py = (int)((float)i.h / 2 + dy * t);
        if (px < 0 || py < 0 || px >= i.w || py >= i.h) break;
        if (i.pixels[4 * ((size_t)py * (size_t)i.w + (size_t)px) + 3] > 128) last = t;
    }
    last = std::min(last + 7 * unit, far / 2);
    return {x + dx * last, y + dy * last};
}

}  // namespace

int chapter_room(const char* name) {
    static const auto all = [] {
        std::map<std::string_view, int> to;
        for (int i = 0; i < kRoomCount; i++) to[kRooms[i].name] = i;
        return to;
    }();
    const auto i = all.find(name);
    return i == all.end() ? -1 : i->second;
}
const char* chapter_room_name(int room) { return kRooms[room].name; }

const std::vector<int>& chapter_page(int room) {
    static const std::vector<int> kNone;
    if (room < 0) return kNone;
    const auto i = pages().find(page_of(kRooms[room].name));
    return i == pages().end() ? kNone : i->second;
}

std::vector<int> chapter_open(int room, const State& s) {
    const std::vector<int>& page = chapter_page(room);
    if (page.empty()) return {};
    std::set<int> seen{page[0], room};
    std::vector<int> next(seen.begin(), seen.end());
    while (!next.empty()) {
        const int from = next.back();
        next.pop_back();
        for (const ChapterLink& l : kLinks)
            if (l.a == from && std::ranges::binary_search(page, (int)l.b) && open(l, s) && seen.insert(l.b).second) next.push_back(l.b);
    }
    return {seen.begin(), seen.end()};
}

Counts chapter_counts(int room, const State& s, int spoilers) {
    Counts out{};
    for (const ChapterMark& m : kMarks)
        if (m.room == room && is_there(m, s) && shown(m, s, spoilers)) out[(size_t)sign_of(m.kind)] += m.count;
    return out;
}
bool chapter_hides(int room, const State& s, int spoilers) {
    return std::ranges::any_of(kMarks, [&](const ChapterMark& m) { return m.room == room && is_there(m, s) && !shown(m, s, spoilers); });
}

std::vector<int> chapter_cards(int room, const State& s) {
    if (room < 0) return {};
    const auto part = [](int r) {
        const std::string page = page_of(kRooms[r].name);
        return page.empty() ? std::string(kRooms[r].name, 3) : page;
    };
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
        Small here;  // the player's room
    };
    Key asked;
    std::shared_ptr<const Drawn> drawn;
    int spoilers = 0;
    State now{};

    // of the thread's own
    std::map<int, std::shared_ptr<const Live>> rooms;
    std::map<int, Small> small;
    std::tuple<float, float, float, Tones> small_for{};
    Work work{"chapter map"};  // the last one: its thread ends before anything else goes

    static Rect cell(const Key& k, int room) {
        int columns = 1, rows = 1;
        for (const int i : chapter_page(k.page)) columns = std::max(columns, kRooms[i].column + 1), rows = std::max(rows, kRooms[i].row + 1);
        const float cw = std::min(k.w / (float)columns, kWidest * k.unit), ch = std::min(k.h / (float)rows, kHighest * k.unit);
        return {k.w / 2 + ((float)kRooms[room].column - (float)columns / 2) * cw, k.h / 2 + ((float)kRooms[room].row - (float)rows / 2) * ch, cw, ch};
    }
    // the part of its place that the map has; the signs are below
    static Rect inner(const Rect& c) { return {c.x + 0.07f * c.w, c.y + 0.06f * c.h, 0.86f * c.w, 0.62f * c.h}; }

    const Small& small_map(int room, const Key& k) {
        const Rect r = inner(cell(k, room));
        if (const auto same = std::tuple(r.w, r.h, k.unit, k.tones); same != small_for) small.clear(), small_for = same;
        const auto [i, is_new] = small.try_emplace(room);
        Small& to = i->second;
        if (!is_new) return to;
        const auto [shape, first] = rooms.try_emplace(room);
        if (first) {
            std::vector<uint8_t> packed;
            std::string err;
            if (file(std::string("map/") + kRooms[room].file + ".bin", packed)) shape->second = read_room(kRooms[room].file, packed, err);
        }
        if (shape->second) {
            std::vector<uint8_t> fate;
            const Ground g = side_view(*shape->second, kRooms[room].depth, fate);
            if (const Rect e = extent(g); e.w > 0) to.plan = small_plan(g, e, k.tones, r.w, r.h, k.unit), to.image = to.plan.image;
        }
        if (!to.image) {  // one without ground
            Raster place((int)r.w, (int)r.h);
            dot(place, r.w / 2, r.h / 2, 11 * k.unit, k.tones[2]), dot(place, r.w / 2, r.h / 2, 9 * k.unit, mix(k.tones[0], k.tones[1], 0.5f));
            to.image = place.take();
        }
        return to;
    }

    std::shared_ptr<const Drawn> draw(const Key& k) {
        auto out = std::make_shared<Drawn>();
        out->key = k;
        const auto elsewhere = [&page = chapter_page(k.page)](const auto& one) { return !std::ranges::binary_search(page, one.first); };
        std::erase_if(rooms, elsewhere), std::erase_if(small, elsewhere);
        Raster to((int)k.w, (int)k.h);
        const auto middle = [&](int room) {
            const Rect r = inner(cell(k, room));
            return std::pair(r.x + r.w / 2, r.y + r.h / 2);
        };
        std::set<std::pair<int, int>> done;
        for (size_t i = 0; i < std::size(kLinks); i++) {
            const int a = kLinks[i].a, b = kLinks[i].b;
            if (!k.links[i] || !done.insert(std::minmax(a, b)).second) continue;
            const auto [ax, ay] = middle(a);
            const auto [bx, by] = middle(b);
            const auto [x0, y0] = end_of(*small_map(a, k).image, ax, ay, bx, by, k.unit);
            const auto [x1, y1] = end_of(*small_map(b, k).image, bx, by, ax, ay, k.unit);
            const int n = std::max(1, (int)(std::hypot(x1 - x0, y1 - y0) / (10 * k.unit)));
            for (int d = 0; d <= n; d++) dot(to, lerp(x0, x1, (float)d / (float)n), lerp(y0, y1, (float)d / (float)n), 2.6f * k.unit, kPath);
        }
        for (const int room : k.open) {
            const Small& one = small_map(room, k);
            const auto [mx, my] = middle(room);
            const float x = mx - (float)one.image->w / 2, y = my - (float)one.image->h / 2, w = (float)one.image->w, h = (float)one.image->h, r = 4 * k.unit;
            for (int i = 0; i < 12 && room == k.room; i++) to.image(*one.image, x + r * std::cos((float)i * kPi / 6), y + r * std::sin((float)i * kPi / 6), w, h, 1, &kHalo);
            to.image(*one.image, x, y, w, h);
            if (room == k.room) out->here = one;
        }
        out->image = to.take();
        return out;
    }
};

ChapterMap::ChapterMap(std::function<bool(const std::string&, std::vector<uint8_t>&)> file, std::function<ImagePtr(art::Sign)> sign) : page_(std::make_unique<Page>()) {
    page_->file = std::move(file), page_->sign = std::move(sign);
}
ChapterMap::~ChapterMap() = default;
void ChapterMap::finish() { page_->work.finish(); }

std::vector<Sprite> ChapterMap::show(const char* name, const State& s, const Tones& tones, float w, float h, float unit, int spoilers, uint32_t signs) {
    Page& p = *page_;
    p.work.take();
    const int room = chapter_room(name);
    if (chapter_page(room).empty()) return p.asked = {}, p.drawn = nullptr, std::vector<Sprite>();
    Page::Key k{chapter_page(room)[0], room, w, h, unit, tones, {}, {}};
    if (s.in_room() && !strcmp(s.room, name)) p.now = s, p.spoilers = spoilers;
    if (!p.now.in_room()) return {};
    k.open = chapter_open(room, p.now);
    k.links.resize(std::size(kLinks));
    for (size_t i = 0; i < std::size(kLinks); i++) k.links[i] = open(kLinks[i], p.now) && std::ranges::binary_search(k.open, (int)kLinks[i].a) && std::ranges::binary_search(k.open, (int)kLinks[i].b);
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
    const auto put = [&](const ImagePtr& i, float x, float y, float tall, int count, float alpha = 1) {
        const float wide = tall * (float)i->w / (float)i->h;
        out.push_back({i, x - wide / 2, y - tall / 2, wide, tall, alpha, count});
    };
    for (const int one : p.drawn->key.open) {
        const Rect c = Page::cell(p.drawn->key, one);
        const Counts all = chapter_counts(one, p.now, spoilers);
        const float tall = std::min(0.3f * c.h, 48 * unit);
        int n = 0;
        for (size_t i = 0; i < all.size(); i++) n += all[i] && signs >> i & 1 && p.sign((art::Sign)i);
        const ImagePtr hint = spoilers == 1 && chapter_hides(one, p.now, 1) ? p.sign(art::Sign::Hint) : nullptr;
        n += hint != nullptr;
        const float step = std::min(1.15f * tall, c.w * 0.92f / (float)std::max(1, n));
        float x = c.x + c.w / 2 - step * (float)(n - 1) / 2;
        for (size_t i = 0; i < all.size(); i++) {
            const ImagePtr image = all[i] && signs >> i & 1 ? p.sign((art::Sign)i) : nullptr;
            if (!image) continue;
            put(image, x, c.y + c.h - tall * 0.55f, tall, all[i]);
            x += step;
        }
        if (hint) put(hint, x, c.y + c.h - tall * 0.55f, tall, 1);
    }
    if (p.drawn->key.room == room)
        if (const ImagePtr head = p.sign((art::Sign)((int)art::Sign::Mario + std::min<int>(p.now.character, 3)))) {
            const Small& here = p.drawn->here;
            const Rect r = Page::inner(Page::cell(p.drawn->key, room));
            const float tall = std::min(0.42f * r.h + 12 * unit, 60 * unit), iw = (float)here.image->w, ih = (float)here.image->h;
            float x = r.x + r.w / 2, y = r.y + r.h / 2;
            if (here.plan.image) x += std::clamp(here.plan.px(p.now.place[0] * kSmaller), 0.0f, iw) - iw / 2, y += std::clamp(here.plan.py(-p.now.place[1] * kSmaller), 0.0f, ih) - ih / 2 - tall * 0.4f;
            put(head, std::clamp(x, tall / 2, w - tall / 2), std::clamp(y, tall / 2, h - tall / 2), tall, 1);
        }
    return out;
}

std::string ChapterMap::describe() const {
    const Page& p = *page_;
    if (!p.drawn) return "no chapter";
    const Page::Key& k = p.drawn->key;
    std::string out = std::string(kRooms[k.page].name) + " at " + kRooms[k.room].name + " rooms " + std::to_string(k.open.size()) + " of " + std::to_string(chapter_page(k.page).size()) + " ways " + std::to_string(std::ranges::count(k.links, true));
    for (const int room : k.open) {
        const Counts all = chapter_counts(room, p.now, p.spoilers);
        std::string has;
        for (size_t i = 0; i < all.size(); i++)
            if (all[i]) has += "-SPLTB"[i] + std::to_string(all[i]);  // shop, people, places, things, save block
        if (!has.empty()) out += std::string(" ") + kRooms[room].name + ":" + has;
    }
    return out;
}

}  // namespace hud
