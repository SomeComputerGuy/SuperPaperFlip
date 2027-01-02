// SPDX-License-Identifier: MPL-2.0
#include "level_map.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "map_art.h"
#include "page.h"
#include "rooms.h"
#include "side_view.h"
#include "work.h"

namespace hud {

namespace {

#include "layouts.inc"

constexpr uint32_t kOrange = LevelMap::kWayPlate, kBlue = LevelMap::kLetterPlate, kInk = 0x2A1C10, kLit = 0xD02858, kPicked = 0xFFC83C;
constexpr float kGrows = 1.4f, kNear = 2;
constexpr float kMargin = 12, kMostScale = 0.34f, kRoomMost = 1.1f, kRoomLeast = 0.385f, kPale = 0.45f, kTurn = 0.25f, kStoreyWait = 0.25f;
constexpr float kGone = -900;

struct Sizes {
    float door, disc, plate, sign, head;
    Sizes operator*(float by) const { return {door * by, disc * by, plate * by, sign * by, head * by}; }
};
constexpr Sizes kSmall{25, 27, 26, 34, 46}, kLarge{56, 40, 38, 54, 60};
constexpr float kDoorTall = 26;

const MapLevel* level_of(int room) {
    if (room < 0) return nullptr;
    const int page = chapter_tables().rooms[(size_t)room].page;
    const auto i = std::ranges::find(kMapLevels, page, &MapLevel::page);
    return i == std::end(kMapLevels) ? nullptr : i;
}
std::span<const MapRoom> rooms_of(const MapLevel& l) { return std::span(kMapRooms).subspan((size_t)l.room, (size_t)l.rooms); }
const MapRoom* place_of(const MapLevel& l, int room) {
    const auto all = rooms_of(l);
    const auto i = std::ranges::find(all, room, &MapRoom::room);
    return i == all.end() ? nullptr : &*i;
}
const ChapterRoom& row(int room) { return chapter_tables().rooms[(size_t)room]; }

struct Window {
    float scale = 1, x = 0, y = 0;
    Spot at(float px, float py) const { return {(px - x) * scale, (y - py) * scale}; }
    bool operator==(const Window&) const = default;
};
struct View {
    float zoom = 1, least = 1, most = 1;
    bool chosen = false;
    float x = 0, y = 0;
    Window now;
    float w = 0, h = 0, rests = 0, shown = 1;
};
constexpr float kRest = 0.15f, kSharpens = 0.2f;
struct Paper {
    MapRoom at;
    bool above = false, turned = false;
    Spot world(float x, float y, float z) const {
        const float in = std::clamp(above ? (float)at.up[1] - z : y - (float)at.up[0], 0.0f, (float)(at.up[1] - at.up[0]));
        const float right = std::clamp(turned ? (float)at.across[1] - x : x - (float)at.across[0], 0.0f, (float)(at.across[1] - at.across[0]));
        return {(float)at.x + right * (float)at.w / (float)std::max(1, at.across[1] - at.across[0]), (float)at.y + in * (float)at.h / (float)std::max(1, at.up[1] - at.up[0])};
    }
    Spot world(const int16_t (&p)[3]) const { return world((float)p[0], (float)p[1], (float)p[2]); }
    Rect on(const Window& w) const {
        const Spot p = w.at((float)at.x, (float)(at.y + at.h));
        return {p.x, p.y, (float)at.w * w.scale, (float)at.h * w.scale};
    }
};
Paper paper_of(const MapRoom& r) { return {r, (row(r.room).what & ChapterRoom::Above) != 0, (row(r.room).what & ChapterRoom::Turned) != 0}; }

struct Facts {
    struct Way {
        const MapWay* row;
        const ChapterLink* link;
        bool open, on;
        bool end[2];
        bool operator==(const Way&) const = default;
    };
    struct Mark { const ChapterMark* row; int index; bool operator==(const Mark&) const = default; };
    int here = -1, goal = -1;
    std::vector<int> known;
    std::vector<Way> ways;
    std::vector<Mark> marks;
    bool operator==(const Facts&) const = default;
};

void find_way(Facts& f, const MapLevel& level, const State& s, int spoilers) {
    std::vector<int> goals;
    const auto rows = std::span(kMapGoals).subspan((size_t)level.goal, (size_t)level.goals);
    for (const bool flagged : {true, false})
        for (const MapGoal& g : rows)
            if (goals.empty() || (flagged && g.flag >= 0))
                if ((g.flag >= 0) == flagged && s.story >= g.from && s.story <= g.to && (g.flag < 0 || !s.flag((uint32_t)g.flag))) goals.push_back(g.room);
    if (goals.empty()) return;
    const auto all = std::span(kMapWays).subspan((size_t)level.way, (size_t)level.ways);
    constexpr float kFar = 1e6f;
    struct Step { float far = kFar; int from = -1, by = -1; bool done = false; };
    std::map<int, Step> steps;
    for (const MapRoom& r : rooms_of(level)) steps[r.room] = {};
    if (!steps.contains(f.here)) return;
    steps[f.here].far = 0;
    for (;;) {
        int next = -1;
        for (const auto& [room, step] : steps) if (!step.done && step.far < kFar && (next < 0 || step.far < steps[next].far)) next = room;
        if (next < 0) break;
        steps[next].done = true;
        for (int i = 0; i < (int)all.size(); i++) {
            const ChapterLink& l = chapter_tables().links[(size_t)all[(size_t)i].link];
            if (l.b < 0 || (l.a != next && l.b != next) || (l.b == next && l.what & ChapterLink::OneWay)) continue;
            const WayIs is = chapter_way_is(l, s, spoilers);
            if (is == WayIs::Hidden) continue;
            Step& to = steps[l.a == next ? l.b : l.a];
            if (const float far = steps[next].far + (is == WayIs::Open ? 1.0f : 100.0f) + (l.what & ChapterLink::OneWay ? 3.0f : 0.0f); far < to.far) to = {far, next, i, false};
        }
    }
    int best = -1, out = -1;
    float least = kFar;
    for (const int g : goals) {
        if (g >= 0) {
            if (steps[g].far < least) least = steps[g].far, best = g, out = -1;
            continue;
        }
        for (int i = 0; i < (int)all.size(); i++) {
            const ChapterLink& l = chapter_tables().links[(size_t)all[(size_t)i].link];
            if (l.b >= 0 || chapter_way_is(l, s, spoilers) != WayIs::Open || steps[l.a].far >= least) continue;
            least = steps[l.a].far, best = l.a, out = i;
        }
    }
    if (best < 0) return;
    std::vector<int> path;
    for (int room = best; room != f.here; room = steps[room].from) path.insert(path.begin(), steps[room].by);
    if (out >= 0) path.push_back(out);
    f.goal = out < 0 && std::ranges::binary_search(f.known, best) ? best : -1;
    for (const int i : path) {
        const auto shown = std::ranges::find(f.ways, &all[(size_t)i], &Facts::Way::row);
        if (shown != f.ways.end()) shown->on = true;
        if (shown == f.ways.end() || !shown->open) break;
    }
}

Facts facts_of(const State& s, int spoilers) {
    Facts f;
    f.here = chapter_room(s.room, s.place);
    const MapLevel* const level = level_of(f.here);
    if (!level) return f;
    const ChapterTables all = chapter_tables();
    f.known = chapter_open(f.here, s, spoilers);
    std::erase_if(f.known, [&](int room) { return !place_of(*level, room); });
    const auto known = [&](int room) { return room >= 0 && std::ranges::binary_search(f.known, room); };
    for (const MapWay& w : std::span(kMapWays).subspan((size_t)level->way, (size_t)level->ways)) {
        const ChapterLink& l = all.links[(size_t)w.link];
        const WayIs is = chapter_way_is(l, s, spoilers);
        if (l.b < 0 && !l.out[0]) continue;
        const bool a = known(l.a), b = known(l.b), open = is == WayIs::Open && a && (b || l.b < 0);
        if (is == WayIs::Hidden || (!open && !w.shut) || (!a && !b)) continue;
        f.ways.push_back({&w, &l, open, false, {a, b && (open || !(l.what & ChapterLink::OneWay))}});
    }
    for (int i = 0; i < (int)all.marks.size(); i++)
        if (known(all.marks[(size_t)i].room) && chapter_there(all.marks[(size_t)i], s, spoilers)) f.marks.push_back({&all.marks[(size_t)i], i});
    find_way(f, *level, s, spoilers);
    return f;
}

std::optional<float> depth_of(int mark) {
    const auto i = std::ranges::lower_bound(kMapDepths, mark, {}, &MapDepth::mark);
    return i != std::end(kMapDepths) && i->mark == mark ? std::optional((float)i->z) : std::nullopt;
}

struct Placed {
    Sprite sprite;
    float x, foot;
    bool door = false;
    int way = -1;
    bool at_b = false;
    bool walks = false;
};
void side_by_side(std::vector<Placed>& all, float w) {
    constexpr float kMayCover = 0.2f;
    std::vector<size_t> order;
    for (size_t i = 0; i < all.size(); i++) if (!all[i].walks) order.push_back(i);
    std::ranges::stable_sort(order, {}, [&](size_t i) { return all[i].x; });
    for (int turn = 0; turn < 40; turn++) {
        bool moved = false;
        for (const size_t i : order) {
            Sprite& one = all[i].sprite;
            if (const float in = std::clamp(one.x, 0.0f, std::max(0.0f, w - one.w)); in != one.x) one.x = in, moved = true;
        }
        for (size_t i = 0; i < order.size(); i++)
            for (size_t n = i + 1; n < order.size(); n++) {
                Placed &left = all[order[i]], &right = all[order[n]];
                Sprite &a = left.sprite, &b = right.sprite;
                const float least = std::min(a.w, b.w), down = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y), over = a.x + a.w - b.x - kMayCover * least;
                if (down < 0.4f * std::min(a.h, b.h) || over < 0.5f || b.x + b.w < a.x) continue;
                const float share = left.door == right.door ? 0.5f : left.door ? 0 : 1;
                if (share > 0 && a.x - over * share < 0) b.x += over - a.x, a.x = 0;
                else if (share < 1 && b.x + b.w + over * (1 - share) > w) a.x -= over - (w - b.w - b.x), b.x = w - b.w;
                else a.x -= over * share, b.x += over * (1 - share);
                moved = true;
            }
        if (!moved) break;
    }
}
float cover(const Rect& a, const Rect& b) { return std::max(0.0f, std::min(a.right(), b.right()) - std::max(a.x, b.x)) * std::max(0.0f, std::min(a.bottom(), b.bottom()) - std::max(a.y, b.y)); }
Rect rect_of(const Sprite& s) { return {s.x, s.y, s.w, s.h}; }

ImagePtr plain(uint32_t rgb) { return std::make_shared<Image>(1, 1, std::vector<uint8_t>{(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb, 255}); }

void paint(Raster& to, Ground in, const std::vector<uint8_t>* fate, const Paper& p, const Window& w, const Tones& tones, float unit) {
    for (size_t i = 0; i < in.floor.size(); i += 3) {
        const float x = in.floor[i] / kSmaller, v = in.floor[i + 2] / kSmaller;
        const float right = (p.turned ? (float)p.at.across[1] - x : x - (float)p.at.across[0]) * (float)p.at.w / (float)std::max(1, p.at.across[1] - p.at.across[0]), up = (p.above ? (float)p.at.up[1] - v : -v - (float)p.at.up[0]) * (float)p.at.h / (float)std::max(1, p.at.up[1] - p.at.up[0]);
        const Spot at = w.at((float)p.at.x + right, (float)p.at.y + up);
        in.floor[i] = at.x, in.floor[i + 2] = at.y;
    }
    paint_ground(to, in, 1, 0, 0, fate, tones, unit, !p.above);
}
void sheet(Raster& to, const Rect& r, const Tones& tones, bool here, float unit) {
    const Outline shape = rounded(r, 7 * unit);
    if (here) to.fill(to.mask(shape, 6.5f * unit), kHalo);
    to.fill(to.mask(shape, (here ? 3.5f : 2) * unit), here ? tones[2] : mix(tones[2], kPaper, 0.35f));
    to.fill(to.mask(shape), here ? kHalo : mix(kPaper, 0xFFFFFF, 0.62f));
}
Tones soft(const Tones& t) { return {mix(t[0], kPaper, 0.35f), mix(t[1], kPaper, 0.25f), mix(t[2], kPaper, 0.35f)}; }

}

struct LevelMap::Body {
    std::function<bool(const std::string&, std::vector<uint8_t>&)> file;
    std::function<ImagePtr(art::Sign)> sign;
    std::function<ImagePtr(const std::string&)> person;
    Words words;
    std::function<ImagePtr(int)> item;

    State now{};
    std::shared_ptr<const Live> live;
    Tones tones{};
    float unit = 1;
    int spoilers = 0;
    uint32_t signs = ~0u;
    Facts facts;
    struct Asked {
        int here = -1, story = -1, spoilers = 0;
        std::array<uint32_t, sizeof State::flags / 4> flags{};
        std::array<uint32_t, 2> maps{};
        uint64_t found = 0;
        bool operator==(const Asked&) const = default;
    } asked;
    bool arrives = false;
    bool missing = false;
    struct { std::shared_ptr<const void> image; Facts facts; uint32_t signs = 0; std::vector<Sprite> all; } level_stands;
    std::map<std::tuple<int, int, bool, bool>, ImagePtr> mouths;
    std::map<int, std::pair<ImagePtr, ImagePtr>> things;
    const ImagePtr dark = plain(kInk), gold = plain(kPicked);
    ImagePtr mover;
    uint32_t mover_tone = 0;

    struct Field {
        float w = 0, h = 0, unit = 0;
        Window window;
        Facts facts;
        Tones tones{};
        bool deep = false;
        uint64_t look = 0;
        int storey = -1;
        MapRoom at{};
        bool same(const Field& o) const {
            return unit == o.unit && facts == o.facts && tones == o.tones && deep == o.deep && look == o.look && storey == o.storey && !std::memcmp(&at, &o.at, sizeof at);
        }
        bool operator==(const Field& o) const { return w == o.w && h == o.h && window == o.window && same(o); }
    };
    struct Drawn {
        Field field;
        ImagePtr image;
        std::shared_ptr<const Storeys> storeys;
    };
    enum { Level, Room, Sharp, kFields };
    std::optional<Field> wanted[kFields];
    std::shared_ptr<const Drawn> drawn[kFields], before, last_sharp;
    float sharpens = 1;
    View view;
    std::vector<Sprite> in_room;
    struct { int room = -1; std::shared_ptr<const Live> live; } other;
    struct { int room = -1; float x = 0, y = 0; } begins;
    int framed = -1;
    bool was_large = false;
    std::map<int, std::shared_ptr<const Live>> shapes;
    float fade = 1, waited = 0;
    int storey = -1;
    float mx = -1, my = 0;
    int of_room = -1;
    std::string told[2];
    std::string lit;
    std::optional<Paper> room_paper;
    uint32_t has = 0;
    Work work{"level maps"};

    std::string name_of(const std::string& key) {
        if (key.empty() || !words) return key;
        std::string name = words(key);
        if (name == kNameless) return {};
        missing |= name.empty();
        return name;
    }
    ImagePtr mouth_of(const ChapterLink& l, float tall, bool on, bool landing) {
        ImagePtr& one = mouths[{l.kind, (int)std::lround(tall), on, landing}];
        if (one) return one;
        const auto [w, h] = mouth_size(l.kind);
        const float u = tall / kDoorTall * 2, edge = 4 * u;
        Raster to((int)std::ceil(w * u + 2 * edge), (int)std::ceil((landing ? 12 : h) * u + 2 * edge));
        if (landing) {
            Outline down;
            tip(down, {w * u / 2 + edge, edge}, {w * u / 2 + edge, 12 * u + edge}, 12 * u);
            to.fill(to.mask(down, 3 * u), 0xFFFFFF), to.fill(to.mask(down), on ? kOrange : kPath);
        } else {
            if (on) {
                Outline around;
                box(around, edge, edge, w * u, h * u);
                to.fill(to.mask(around, 3.6f * u), kOrange);
            }
            mouth(to, l.kind, {edge, edge, w * u, h * u}, u);
        }
        return one = to.take();
    }
    ImagePtr picture_of(const ChapterMark& m) {
        ImagePtr one = m.figure[0] ? person(m.figure) : sign(m.sign);
        if (m.kind == ChapterMark::Key && m.item && item) {
            if (const ImagePtr own = item(m.item)) {
                auto& [from, with] = things[m.item];
                if (from != own) from = own, with = rimmed(own, (float)own->h / 22);
                one = with;
            } else missing = true;
        }
        missing |= !one;
        return one;
    }

    struct Scene {
        std::vector<Placed> stands;
        std::vector<Sprite> out;
        std::string told;
    };
    static Sprite standing(const ImagePtr& image, const Spot& foot, float tall) {
        const float h = tall * even(*image), w = h * (float)image->w / (float)image->h;
        return {image, foot.x - w / 2, foot.y - h, w, h};
    }
    void stand(Scene& to, const Window& w, const Sizes& size, const std::function<std::optional<Paper>(int)>& paper, bool deep, bool now_there) {
        for (size_t i = 0; i < facts.ways.size(); i++) {
            const Facts::Way& f = facts.ways[i];
            for (const bool at_b : {false, true}) {
                if (!f.end[at_b] || (!now_there && f.link->what & ChapterLink::Near)) continue;
                const int room = at_b ? f.link->b : f.link->a;
                const auto p = paper(room);
                if (!p) continue;
                const auto same = [&](const Facts::Way& o) {
                    for (const bool b : {false, true})
                        if (o.end[b] && o.open == f.open && o.link->kind == f.link->kind && !std::strcmp(o.row->letter, f.row->letter) && (b ? o.link->b : o.link->a) == room && std::abs(o.row->ends[b][0] - f.row->ends[at_b][0]) < 30 && std::abs(o.row->ends[b][1] - f.row->ends[at_b][1]) < 30) {
                            const bool lands = b && o.link->what & ChapterLink::OneWay, here = at_b && f.link->what & ChapterLink::OneWay;
                            if (!lands && (here || (&o < &f && !(f.on && !o.on)) || (&o > &f && o.on && !f.on))) return true;
                        }
                    return false;
                };
                if (std::ranges::any_of(facts.ways, same)) continue;
                const Spot world = p->world(f.row->ends[at_b]), at = w.at(world.x, world.y);
                const bool landing = at_b && f.link->what & ChapterLink::OneWay;
                const ImagePtr image = mouth_of(*f.link, size.door * unit, f.on, landing);
                const float h = size.door * unit / kDoorTall * (float)image->h / (size.door * unit / kDoorTall * 2), wide = h * (float)image->w / (float)image->h, edge = 4 * size.door * unit / kDoorTall, foot = std::max(at.y, h - edge);
                Placed s{{image, at.x - wide / 2, foot - h + edge, wide, h, f.open ? 1 : kPale}, at.x, foot, true, (int)i, at_b};
                s.sprite.says = says(f, landing);
                to.stands.push_back(s);
            }
        }
        for (const Facts::Mark& m : facts.marks) {
            const auto p = paper(m.row->room);
            if (!p || !(signs >> (int)chapter_button(*m.row) & 1)) continue;
            const ImagePtr image = picture_of(*m.row);
            if (!image) continue;
            const ChapterRoom& r = row(m.row->room);
            const float right = m.row->at < 0 ? 0.5f : (float)m.row->at / 100, up = (float)m.row->up / 100;
            const bool above = r.what & ChapterRoom::Above;
            float x = lerp(r.low[0], r.high[0], r.what & ChapterRoom::Turned ? 1 - right : right), y = above ? 0 : lerp(r.low[1], r.high[1], up), z = above && !deep ? lerp(r.high[2], r.low[2], up) : depth_of(m.index).value_or((float)(r.low[2] + r.high[2]) / 2);
            bool walks = false;
            if (now_there && live && m.row->name[0])
                for (const Live::Thing& t : live->things) if (t.name == m.row->name && t.place[1] > kGone && (t.kind == Live::Thing::Person || t.kind == Live::Thing::Keeper)) x = t.place[0], y = t.place[1], z = t.place[2], walks = t.kind == Live::Thing::Person;
            const Spot world = p->world(x, y, z), at = w.at(world.x, world.y);
            const auto like = [&](const Placed& o) { return !walks && !o.walks && !o.door && o.sprite.image == image && std::fabs(o.x - at.x) < 1.1f * size.sign * unit && std::fabs(o.foot - at.y) < 0.5f * size.sign * unit; };
            if (const auto one = std::ranges::find_if(to.stands, like); one != to.stands.end()) {
                one->sprite.count = std::max<int>(1, one->sprite.count) + std::max<int>(1, m.row->count);
                continue;
            }
            to.stands.push_back({standing(image, at, size.sign * unit), at.x, at.y});
            to.stands.back().walks = walks;
            if (Sprite& one = to.stands.back().sprite; one.y < 0) one.y = 0;
            to.stands.back().sprite.count = m.row->count;
            to.stands.back().sprite.says = says(*m.row);
            if (m.row->kind == ChapterMark::Key) to.stands.back().sprite.item = m.row->item;
            to.told += std::string(" ") + r.name + ":" + (m.row->figure[0] ? m.row->figure : std::to_string((int)m.row->sign)) + "@" + std::to_string(m.row->at);
        }
    }
    void put(const Scene& scene, std::vector<Sprite>& out) const {
        for (const Placed& s : scene.stands)
            if (const float mid = s.sprite.x + s.sprite.w / 2; std::fabs(mid - s.x) > 0.3f * s.sprite.w) {
                const float thick = 2.5f * unit, left = std::min(mid, s.x);
                out.push_back({dark, left, s.foot - thick / 2, std::fabs(mid - s.x), thick}), out.push_back({dark, s.x - 2 * thick, s.foot - 2 * thick, 4 * thick, 4 * thick});
            }
        for (const Placed& s : scene.stands) if (s.walks) out.push_back(s.sprite);
        for (const bool door : {true, false})
            for (const Placed& s : scene.stands) if (s.door == door && !s.walks) out.push_back(s.sprite);
        out.insert(out.end(), scene.out.begin(), scene.out.end());
    }
    static int says(const Facts::Way& f, bool landing = false) { return (int)(!f.open ? Word::KeyPale : f.on ? Word::KeyStory : landing ? Word::KeyLands : f.row->letter[0] ? Word::KeyLetter : Word::MarkWay); }
    static int says(const ChapterMark& m) {
        switch (m.kind) {
            case ChapterMark::Chest: return (int)Word::MarkChest;
            case ChapterMark::Item: case ChapterMark::Key: return (int)Word::MarkItem;
            case ChapterMark::Card: return (int)Word::MarkCard;
            case ChapterMark::Treasure: return (int)Word::MarkTreasure;
            case ChapterMark::Save: return (int)Word::MarkSave;
            case ChapterMark::Heal: return (int)Word::MarkHeal;
            case ChapterMark::Lock: return (int)Word::MarkLock;
            case ChapterMark::Star: return (int)Word::MarkStar;
            case ChapterMark::Pillar: return (int)Word::MarkPillar;
            case ChapterMark::Boss: return (int)Word::MarkBoss;
            case ChapterMark::Joins: return (int)Word::MarkJoins;
            case ChapterMark::Task: return (int)Word::MarkTask;
            case ChapterMark::Hidden: return (int)Word::MarkSecret;
            case ChapterMark::Person: return (int)Word::MarkPerson;
            case ChapterMark::Shop: break;
        }
        switch (m.sign) {
            case art::Sign::Inn: return (int)Word::MarkInn;
            case art::Sign::Fortune: return (int)Word::MarkFortune;
            case art::Sign::Cards: return (int)Word::MarkCardShop;
            case art::Sign::Cook: return (int)Word::MarkCook;
            case art::Sign::Bar: return (int)Word::MarkBar;
            case art::Sign::People: return (int)(std::strcmp(m.name, "roten") && std::strcmp(m.name, "mapshop") ? Word::MarkPerson : Word::MarkShop);
            default: return (int)Word::MarkShop;
        }
    }
    Sprite disc(const Facts::Way& f, float mid, float y, float tall) const { return {nullptr, mid - tall / 2, y, tall, tall, 1, 1, f.row->letter, false, f.on ? kOrange : kBlue, true, says(f)}; }
    void light(std::vector<Sprite>& all) const {
        if (lit.empty()) return;
        for (Sprite& one : all)
            if (one.disc && one.text == lit) one.x -= one.w * (kGrows - 1) / 2, one.y -= one.h * (kGrows - 1), one.w *= kGrows, one.h *= kGrows, one.plate = kLit;
        std::ranges::stable_partition(all, [&](const Sprite& one) { return !one.disc || one.text != lit; });
    }
    std::vector<Spot> ends_of(const std::string& letter) const {
        std::vector<Spot> all;
        for (const Facts::Way& f : facts.ways)
            for (const bool b : {false, true})
                if (f.open && f.end[b] && letter == f.row->letter && room_paper && (b ? f.link->b : f.link->a) == of_room) all.push_back(room_paper->world(f.row->ends[b]));
        return all;
    }
    Sprite plate(const std::string& text, float x, float y, float tall, bool on) const { return {nullptr, x, y, std::max(tall, wide_of(text, tall)), tall, 1, 1, text, true, on ? kOrange : 0}; }
    std::string label(int room) {
        const std::string number = chapter_number(room, now), name = row(room).title[0] ? name_of(row(room).title) : std::string();
        if (!name.empty() && !std::strncmp(row(room).name, "mac_", 4)) return name;
        return half(room, number.empty() || (number[0] >= 'A' && !std::strncmp(row(room).name, "mac_", 4)) ? name : name.empty() ? number : number + "  " + name);
    }
    std::string half(int room, const std::string& text) const {
        const MapLevel* const level = level_of(room);
        const MapRoom* const at = level ? place_of(*level, room) : nullptr;
        return at && at->w < at->across[1] - at->across[0] - 1 ? text + "  \u00BD" : text;
    }

    std::shared_ptr<const Live> shape_of(int room) {
        const auto [one, first] = shapes.try_emplace(room);
        if (first) {
            std::vector<uint8_t> packed;
            std::string err;
            if (file(std::string("map/") + row(room).file + ".bin", packed)) one->second = read_room(row(room).file, packed, err);
        }
        return one->second;
    }
    static Ground part(const Live& live, const Paper& p, bool small) {
        const ChapterRoom& of = row(p.at.room);
        Live some = live;
        const float wide = (float)(of.high[0] - of.low[0]), high = (float)std::max(1, of.high[1] - of.low[1]);
        for (size_t i = 0; i < some.shapes.size(); i++) {
            const Shape& s = *some.shapes[i];
            if (!s.box.there()) continue;
            constexpr float kSlack = 6;
            if (s.box.high[2] < (float)of.low[2] - kSlack || s.box.low[2] > (float)of.high[2] + kSlack) some.moves[i] = true;
            if (p.above || s.attributes & Shape::Ladder) continue;
            const float w = s.box.high[0] - s.box.low[0], h = s.box.high[1] - s.box.low[1];
            if (small && (w < 0.03f * wide || (w < 0.12f * wide && h > 0.5f * high))) some.moves[i] = true;
        }
        std::vector<uint8_t> fate;
        const Ground all = p.above ? ground_from_above(some) : side_view(some, of.depth, fate);
        Ground in;
        for (size_t i = 0; i < all.kinds.size(); i++) {
            const float* f = &all.floor[9 * i];
            const float left = std::min({f[0], f[3], f[6]}) / kSmaller, right = std::max({f[0], f[3], f[6]}) / kSmaller, top = std::min({f[2], f[5], f[8]}) / kSmaller, low = std::max({f[2], f[5], f[8]}) / kSmaller;
            if (!p.above && (all.kinds[i] == Obstacle || (right - left > 0.85f * wide && low - top > 0.6f * high))) continue;
            if (right < (float)of.low[0] - 50 || left > (float)of.high[0] + 50) continue;
            in.add(*(const float(*)[9])f, all.kinds[i]);
        }
        return in;
    }
    void passage(Raster& to, const Field& k, const Facts::Way& f, const MapLevel& level) const {
        if (!f.row->passage || !f.end[0] || !f.end[1]) return;
        Spot p[2];
        for (const bool b : {false, true}) {
            const Paper paper = paper_of(*place_of(level, b ? f.link->b : f.link->a));
            const Spot world = paper.world(f.row->ends[b]);
            p[b] = k.window.at(world.x, world.y);
        }
        const float door = kSmall.door * k.unit;
        std::vector<Spot> line;
        if (f.row->passage == 1) {
            line = {{p[0].x, p[0].y - door / 2}, {p[1].x, p[1].y - door / 2}};
        } else {
            const bool low = p[0].y > p[1].y;
            const float x = (p[0].x + p[1].x) / 2;
            line = {{x, low ? p[0].y - door : p[0].y}, {x, low ? p[1].y : p[1].y - door}};
        }
        if (f.on) {
            Outline wide;
            bar(wide, line[0], line[1], 12 * k.unit);
            to.fill(to.mask(wide), kOrange);
        }
        way(to, *f.link, line, k.unit);
        if (!f.open) return;
    }
    std::shared_ptr<const Drawn> draw_level(const Field& k) {
        auto out = std::make_shared<Drawn>();
        out->field = k;
        const MapLevel& level = *level_of(k.facts.here);
        std::erase_if(shapes, [&](const auto& one) { return !place_of(level, one.first); });
        Raster to((int)k.w, (int)k.h);
        for (const int room : k.facts.known) {
            const Paper p = paper_of(*place_of(level, room));
            const Rect r = p.on(k.window);
            sheet(to, r, k.tones, room == k.facts.here, k.unit);
            const std::shared_ptr<const Live> from = shape_of(room);
            if (!from || r.x > k.w || r.y > k.h || r.right() < 0 || r.bottom() < 0) continue;
            to.clip(to.mask(rounded(r, 7 * k.unit)));
            paint(to, part(*from, p, true), nullptr, p, k.window, soft(k.tones), 0.5f * k.unit);
            to.unclip();
        }
        for (const Facts::Way& f : k.facts.ways) passage(to, k, f, level);
        out->image = to.take();
        return out;
    }
    std::shared_ptr<const Drawn> draw_room(const Field& k, const Live& from, const State& s) const {
        auto out = std::make_shared<Drawn>();
        out->field = k;
        Paper p = paper_of(k.at);
        p.above |= k.deep;
        const Rect r = p.on(k.window);
        Raster to((int)k.w, (int)k.h);
        sheet(to, r, k.tones, true, k.unit);
        if (from.shapes.empty()) return out->image = to.take(), out;
        const Ground ground = part(from, p, false);
        std::vector<uint8_t> fate;
        if (k.deep) {
            out->storeys = std::make_shared<const Storeys>(ground);
            const int at = k.storey >= 0 ? k.storey : out->storeys->storey(s.place[0] * kSmaller, s.place[1] * kSmaller, s.place[2] * kSmaller, 0, 0);
            out->field.storey = k.storey;
            if (at < (int)out->storeys->cuts().size()) fate = out->storeys->fate(at);
        }
        to.clip(to.mask(rounded(r, 7 * k.unit)));
        paint(to, ground, fate.empty() ? nullptr : &fate, p, k.window, k.tones, k.unit);
        to.unclip();
        out->image = to.take();
        return out;
    }
    void order(int which, Field k, const std::shared_ptr<const Live>& from = {}) {
        if (wanted[which] && *wanted[which] == k) return;
        wanted[which] = k;
        work.run([this, which, k = std::move(k), from, s = now]() -> std::function<void()> {
            std::shared_ptr<const Drawn> made = which == Level ? draw_level(k) : draw_room(k, *from, s);
            return [this, which, made] {
                if (!wanted[which] || !(*wanted[which] == made->field)) return;
                if (which == Sharp) last_sharp = drawn[which], sharpens = 0;
                if (which == Room && drawn[Room] && drawn[Room]->field.at.room == made->field.at.room && drawn[Room]->field.w == made->field.w) before = drawn[Room], fade = 0;
                drawn[which] = made;
            };
        });
    }
    std::shared_ptr<const Live> live_of(int room) {
        if (room == facts.here) return live;
        if (other.room != room) {
            other = {room, nullptr};
            work.run([this, room]() -> std::function<void()> {
                std::shared_ptr<const Live> read = shape_of(room);
                if (!read) read = std::make_shared<const Live>();
                return [this, room, read] { if (other.room == room) other.live = read; };
            });
        }
        return other.live;
    }

    Window look_at(const Window& all, float w_all, float h_all, float w, float h, const Spot& middle, float seconds) {
        View& v = view;
        v.zoom = std::clamp(v.zoom, v.least, v.most);
        Window win = all;
        win.scale *= v.zoom, w_all *= v.zoom, h_all *= v.zoom;
        const auto shift = [](float at, float field, float whole) { return whole <= field ? (field - whole) / 2 : std::clamp(field / 2 - at, field - whole, 0.0f); };
        const Spot at = v.chosen ? win.at(v.x, v.y) : Spot{middle.x * v.zoom, middle.y * v.zoom};
        win.x -= shift(at.x, w, w_all) / win.scale, win.y += shift(at.y, h, h_all) / win.scale;
        if (v.chosen) v.x = win.x + w / 2 / win.scale, v.y = win.y - h / 2 / win.scale;
        v.rests = win == v.now ? v.rests + seconds : 0;
        v.now = win, v.w = w, v.h = h, v.shown = v.zoom;
        return win;
    }
    static Rect lies(const Field& f, const Window& seen) {
        const float by = seen.scale / f.window.scale;
        return {(f.window.x - seen.x) * seen.scale, (seen.y - f.window.y) * seen.scale, f.w * by, f.h * by};
    }
    void sharpen(const Field& all, const Window& seen, float w, float h, float seconds, const std::shared_ptr<const Live>& from, std::vector<Sprite>& out) {
        if (view.zoom <= 1) return;
        Field k = all;
        k.window = seen, k.w = std::ceil(w), k.h = std::ceil(h);
        if (view.rests >= kRest) order(Sharp, k, from);
        sharpens = std::min(1.0f, sharpens + seconds / kSharpens);
        if (sharpens >= 1) last_sharp = nullptr;
        for (const auto& one : {last_sharp, drawn[Sharp]}) {
            if (!one || !one->field.same(all)) continue;
            const Rect r = lies(one->field, seen);
            const float alpha = one == drawn[Sharp] ? sharpens : 1;
            if (alpha >= 1 && r.x < 1 && r.y < 1 && r.right() > w - 1 && r.bottom() > h - 1) for (Sprite& under : out) under.alpha = 0;
            out.push_back({one->image, r.x, r.y, r.w, r.h, alpha});
        }
    }
};

LevelMap::LevelMap(std::function<bool(const std::string&, std::vector<uint8_t>&)> file, std::function<ImagePtr(art::Sign)> sign, std::function<ImagePtr(const std::string&)> person, Words words, std::function<ImagePtr(int)> item) : body_(std::make_unique<Body>()) {
    body_->file = std::move(file), body_->sign = std::move(sign), body_->person = std::move(person), body_->words = std::move(words), body_->item = std::move(item);
}
LevelMap::~LevelMap() = default;
void LevelMap::finish() { body_->work.finish(); }
bool LevelMap::has(int room) {
    const MapLevel* const level = level_of(room);
    return level && place_of(*level, room);
}
uint32_t LevelMap::kinds() const { return body_->has; }

void LevelMap::zoom(float factor, float x, float y) {
    View& v = body_->view;
    if (v.w <= 0) return;
    const float zoom = std::clamp(v.zoom * factor, v.least, v.most), scale = v.now.scale * zoom / v.shown;
    if (zoom == v.zoom) return;
    v.zoom = v.shown = zoom;
    v.x = v.now.x + x / v.now.scale - (x - v.w / 2) / scale, v.y = v.now.y - y / v.now.scale + (y - v.h / 2) / scale;
    v.chosen = zoom > v.least, v.rests = 0;
    v.now.scale = scale, v.now.x = v.x - v.w / 2 / scale, v.now.y = v.y + v.h / 2 / scale;
}
void LevelMap::zoom(float factor) {
    View& v = body_->view;
    v.zoom = std::clamp(v.zoom * factor, v.least, v.most);
    if (v.zoom <= v.least) v.chosen = false;
}
void LevelMap::move(float dx, float dy) {
    View& v = body_->view;
    if (v.w <= 0) return;
    if (!v.chosen) v.x = v.now.x + v.w / 2 / v.now.scale, v.y = v.now.y - v.h / 2 / v.now.scale;
    v.chosen = true, v.rests = 0;
    v.x -= dx / v.now.scale, v.y += dy / v.now.scale, v.now.x -= dx / v.now.scale, v.now.y += dy / v.now.scale;
}
void LevelMap::mario() {
    View& v = body_->view;
    v.chosen = false;
    v.zoom = std::max(v.zoom, std::min(kNear, v.most));
}
bool LevelMap::letter(int step) {
    Body& b = *body_;
    std::vector<std::string> all;
    for (const Facts::Way& f : b.facts.ways)
        if (f.open && f.row->letter[0] && std::ranges::find(all, std::string(f.row->letter)) == all.end() && !b.ends_of(f.row->letter).empty()) all.push_back(f.row->letter);
    if (all.empty()) return false;
    std::ranges::sort(all, [](const std::string& x, const std::string& y) { return std::pair(x.size(), x) < std::pair(y.size(), y); });
    const int count = (int)all.size(), was = (int)(std::ranges::find(all, b.lit) - all.begin());
    b.lit = all[(size_t)(was == count ? step > 0 ? 0 : count - 1 : (was + step + count) % count)];
    View& v = b.view;
    if (!movable() || v.w <= 0) return true;
    const std::vector<Spot> ends = b.ends_of(b.lit);
    Spot low = ends[0], high = ends[0];
    for (const Spot& at : ends) low = {std::min(low.x, at.x), std::min(low.y, at.y)}, high = {std::max(high.x, at.x), std::max(high.y, at.y)};
    const bool fits = (high.x - low.x) * v.now.scale < 0.8f * v.w && (high.y - low.y) * v.now.scale < 0.8f * v.h;
    v.chosen = true, v.x = fits ? (low.x + high.x) / 2 : ends[0].x, v.y = fits ? (low.y + high.y) / 2 : ends[0].y;
    return true;
}
const std::string& LevelMap::lit() const { return body_->lit; }
void LevelMap::unlight() { body_->lit.clear(); }
ImagePtr LevelMap::door(bool on, bool landing) { return body_->mouth_of({ChapterLink::Door}, kLarge.door, on, landing); }
bool LevelMap::movable() const {
    const View& v = body_->view;
    const auto& drawn = body_->drawn[Body::Room];
    return drawn && (drawn->field.w * v.zoom > v.w + 1 || drawn->field.h * v.zoom > v.h + 1);
}

bool LevelMap::known(int room) const { return std::ranges::binary_search(body_->facts.known, room); }
int LevelMap::here() const { return body_->facts.here; }
void LevelMap::frame(int room) { body_->framed = room; }
void LevelMap::begin_at(int room, float x, float y) {
    body_->begins = {};
    for (const Found& one : rooms())
        if (one.room == room) body_->begins = {room, std::clamp((x - one.at.x) / one.at.w, 0.0f, 1.0f), std::clamp((one.at.bottom() - y) / one.at.h, 0.0f, 1.0f)};
}
std::vector<LevelMap::Found> LevelMap::rooms() {
    Body& b = *body_;
    std::vector<Found> all;
    const MapLevel* const level = level_of(b.facts.here);
    const auto& drawn = b.drawn[Body::Level];
    const auto& wanted = b.wanted[Body::Level];
    if (!level || b.arrives || !drawn || level_of(drawn->field.facts.here) != level || (wanted && (drawn->field.w != wanted->w || drawn->field.h != wanted->h))) return all;
    for (const int room : drawn->field.facts.known)
        if (known(room)) all.push_back({room, paper_of(*place_of(*level, room)).on(drawn->field.window), b.label(room)});
    const auto number = [&](const Found& one) {
        const int n = std::atoi(chapter_number(one.room, b.now));
        return n ? n : std::numeric_limits<int>::max();
    };
    std::ranges::stable_sort(all, {}, number);
    return all;
}
int LevelMap::room_at(float x, float y, float finger) {
    int best = -1;
    std::pair least{finger, std::numeric_limits<float>::max()};
    for (const Found& one : rooms()) {
        const Rect& r = one.at;
        const std::pair far{std::hypot(std::max({r.x - x, x - r.right(), 0.0f}), std::max({r.y - y, y - r.bottom(), 0.0f})), r.w * r.h};
        if (far < least) least = far, best = one.room;
    }
    return best;
}
std::optional<LevelMap::Sign> LevelMap::sign_at(float x, float y, float finger) const {
    const View& v = body_->view;
    const Sprite* best = nullptr;
    std::pair least{finger, std::numeric_limits<float>::max()};
    for (const Sprite& one : body_->in_room) {
        if (one.says < 0) continue;
        const Rect r = rect_of(one);
        const std::pair far{std::hypot(std::max({r.x - x, x - r.right(), 0.0f}), std::max({r.y - y, y - r.bottom(), 0.0f})), std::hypot(r.x + r.w / 2 - x, r.y + r.h / 2 - y)};
        if (far < least) least = far, best = &one;
    }
    if (!best || v.w <= 0) return {};
    return Sign{best->says, best->item, v.now.x + (best->x + best->w / 2) / v.now.scale, v.now.y - (best->y + best->h) / v.now.scale, best->w, best->h};
}
Rect LevelMap::follow(Sign& sign) const {
    const Window& now = body_->view.now;
    const Spot at = now.at(sign.x, sign.y);
    Rect is{at.x - sign.w / 2, at.y - sign.h, sign.w, sign.h};
    float least = 2 * std::max(sign.w, sign.h);
    for (const Sprite& one : body_->in_room)
        if (const float far = std::hypot(one.x + one.w / 2 - at.x, one.y + one.h - at.y); one.says == sign.says && one.item == sign.item && far < least) least = far, is = rect_of(one);
    sign = {sign.says, sign.item, now.x + (is.x + is.w / 2) / now.scale, now.y - is.bottom() / now.scale, is.w, is.h};
    return is;
}

float LevelMap::level_height(int room, float w, float h, float unit) {
    const MapLevel* const level = level_of(room);
    if (!level) return 0;
    float left = kMost, right = kLeast, low = kMost, high = kLeast;
    for (const MapRoom& r : rooms_of(*level)) left = std::min(left, (float)r.x), right = std::max(right, (float)(r.x + r.w)), low = std::min(low, (float)r.y), high = std::max(high, (float)(r.y + r.h));
    const float m = 2 * kMargin * unit, most = h - 210 * unit;
    return std::round(std::clamp((high - low) * (w - m) / (right - left) + m + kSmall.plate * unit, 0.45f * h, std::max(0.45f * h, most)));
}

void LevelMap::look(const char* room, const State& s, const std::shared_ptr<const Live>& live, const Tones& tones, float unit, int spoilers, uint32_t signs) {
    Body& b = *body_;
    b.work.take();
    b.arrives = std::strcmp(room, s.room) != 0;
    b.tones = tones, b.unit = unit, b.signs = signs, b.spoilers = spoilers;
    if (!s.in_room()) return;
    b.now = s;
    if (live && !std::strcmp(live->room, s.room)) b.live = live;
    else if (b.live && std::strcmp(b.live->room, s.room)) b.live = nullptr;
    Body::Asked asked{chapter_room(s.room, s.place), s.story, spoilers, {}, {}, s.found};
    std::ranges::copy(s.flags, asked.flags.begin()), std::ranges::copy(s.maps_owned, asked.maps.begin());
    if (asked != b.asked) b.asked = asked, b.facts = facts_of(s, spoilers);
}

std::vector<Sprite> LevelMap::level(float w, float h, float seconds) {
    Body& b = *body_;
    const MapLevel* const level = level_of(b.facts.here);
    if (!level || b.arrives || b.facts.known.empty() || !place_of(*level, b.facts.here)) return {};
    const float unit = b.unit, m = kMargin * unit;
    Body::Field k;
    k.w = w, k.h = h, k.unit = unit, k.facts = b.facts, k.tones = b.tones;
    float left = kMost, right = kLeast, low = kMost, high = kLeast;
    for (const int room : b.facts.known) {
        const MapRoom& r = *place_of(*level, room);
        left = std::min(left, (float)r.x), right = std::max(right, (float)(r.x + r.w)), low = std::min(low, (float)r.y), high = std::max(high, (float)(r.y + r.h));
    }
    const float top = m + kSmall.plate * unit / 2;
    k.window.scale = std::min({(w - 2 * m) / (right - left), (h - top - m) / (high - low), kMostScale * unit});
    k.window.x = (left + right) / 2 - w / 2 / k.window.scale, k.window.y = (low + high) / 2 + (top + (h - top - m) / 2) / k.window.scale;
    k.facts.marks.clear();
    b.order(Body::Level, k);
    if (!b.drawn[0] || b.drawn[0]->field.w != w || b.drawn[0]->field.h != h || level_of(b.drawn[0]->field.facts.here) != level) return {};
    if (!(b.drawn[0]->field == k)) k = b.drawn[0]->field;
    std::vector<Sprite> out, marks;
    const auto paper = [&](int room) { return std::optional(paper_of(*place_of(*level, room))); };
    const Spot me = paper(b.facts.here)->world(b.now.place[0], b.now.place[1], b.now.place[2]);
    out = {{b.drawn[0]->image, 0, 0, w, h}};
    if (b.framed >= 0 && known(b.framed) && place_of(*level, b.framed)) {
        const Rect r = paper(b.framed)->on(k.window);
        const float thick = 6 * unit;
        out.push_back({b.gold, r.x - thick, r.y - thick, r.w + 2 * thick, thick}), out.push_back({b.gold, r.x - thick, r.bottom(), r.w + 2 * thick, thick});
        out.push_back({b.gold, r.x - thick, r.y, thick, r.h}), out.push_back({b.gold, r.right(), r.y, thick, r.h});
    }
    const Sizes size = kSmall;
    if (auto& made = b.level_stands; !b.missing && made.image == b.drawn[0] && made.facts == b.facts && made.signs == b.signs) {
        marks = made.all;
    } else {
        b.missing = false;
        Body::Scene scene;
        b.stand(scene, k.window, size, paper, false, false);
        side_by_side(scene.stands, w);
        std::vector<Rect> taken;
        struct Disc { size_t at; int room; std::array<Rect, 3> could; };
        std::vector<Disc> discs;
        const auto settle = [&](const Disc& d, const auto& also) {
            Sprite& one = scene.out[d.at];
            float least = kMost;
            for (size_t i = 0; i < d.could.size(); i++) {
                const Rect& at = d.could[i];
                float cost = i ? 0.15f * at.w * at.h : 0;
                if (at.x < 0 || at.right() > w || at.y < 0) continue;
                for (const Placed& o : scene.stands) cost += cover(at, rect_of(o.sprite)) * (o.door ? 0.5f : 1);
                for (const Disc& o : discs) if (o.at != d.at) cost += cover(at, rect_of(scene.out[o.at]));
                for (const Rect& o : also) cost += cover(at, o);
                if (cost < least) least = cost, one.x = at.x, one.y = at.y;
            }
        };
        for (const Placed& s : scene.stands) {
            taken.push_back(rect_of(s.sprite));
            if (!s.door) continue;
            const Facts::Way& f = b.facts.ways[(size_t)s.way];
            const std::string out_to = f.link->b < 0 ? b.name_of(f.link->out) : std::string();
            if ((!f.row->letter[0] && out_to.empty()) || !f.open) continue;
            Sprite one = b.disc(f, s.sprite.x + s.sprite.w / 2, s.sprite.y - (size.disc - 4) * unit, size.disc * unit);
            if (!out_to.empty()) one = b.plate(out_to, one.x, one.y, size.plate * unit, f.on), one.x = s.sprite.x + (s.sprite.w - one.w) / 2;
            const int room = s.at_b ? f.link->b : f.link->a;
            if (std::ranges::any_of(discs, [&](const Disc& o) { const Sprite& other = scene.out[o.at]; return o.room == room && other.text == one.text && std::fabs(other.x - one.x) < 0.8f * one.w && std::fabs(other.y - one.y) < one.h; })) continue;
            scene.out.push_back(one);
            const float beside = s.sprite.y + (s.sprite.h - one.h) / 2;
            const Disc disc{scene.out.size() - 1, room, {rect_of(one), {s.sprite.x + s.sprite.w - 3 * unit, beside, one.w, one.h}, {s.sprite.x - one.w + 3 * unit, beside, one.w, one.h}}};
            discs.push_back(disc);
        }
        std::vector<Rect> plates;
        for (const Disc& one : discs) settle(one, plates);
        std::vector<Rect> between;
        for (const Facts::Way& f : b.facts.ways)
            if (f.row->passage == 2 && f.end[0] && f.end[1]) {
                const Spot p = paper(f.link->a)->world(f.row->ends[0]), q = paper(f.link->b)->world(f.row->ends[1]);
                const Spot one = k.window.at(p.x, p.y), other = k.window.at(q.x, q.y);
                between.push_back({(one.x + other.x) / 2 - 10 * unit, std::min(one.y, other.y), 20 * unit, std::fabs(one.y - other.y)});
            }
        std::vector<Rect> papers;
        for (const int room : b.facts.known) papers.push_back(paper(room)->on(k.window));
        for (size_t i = 0; i < papers.size(); i++) {
            const int room = b.facts.known[i];
            const std::string text = b.label(room);
            scene.told += std::string(" ") + row(room).name + (room == b.facts.here ? "!" : "") + (room == b.facts.goal ? "^" : "") + "#" + text;
            if (text.empty()) continue;
            Sprite one = b.plate(text, papers[i].x + 4 * unit, papers[i].y - 0.55f * size.plate * unit, size.plate * unit, room == b.facts.goal);
            float least = kMost;
            Rect best = rect_of(one);
            const bool inside_town = !std::strncmp(row(room).name, "mac_", 4);
            enum { Edge, Below, Above };
            for (const int side : {Edge, Below, Above})
                for (float x = papers[i].x - one.w / 2; x <= papers[i].right() - one.w / 2; x += 4 * unit) {
                    const Rect at{std::clamp(x, 0.0f, std::max(0.0f, w - one.w)), side == Below ? papers[i].bottom() - 0.45f * one.h : one.y - (side == Above ? size.disc * unit : 0), one.w, one.h};
                    if (at.y < 0 || (side == Above && one.w < papers[i].w)) continue;
                    float cost = std::fabs(x - one.x) * 0.02f * unit + (side == Edge ? 0 : inside_town ? 700 : side == Below ? 60 : 150) * unit * unit + 2 * one.h * std::max({0.0f, papers[i].x - x, x + one.w - papers[i].right()}) * 0.25f + (at.bottom() > h ? kMost : 0);
                    for (const Rect& o : taken) cost += 2 * cover(at, o);
                    for (const Rect& o : between) cost += 0.7f * cover(at, o);
                    for (const Disc& o : discs) cost += 3 * cover(at, rect_of(scene.out[o.at]));
                    for (size_t n = 0; n < papers.size(); n++) if (n != i) cost += (side == Below ? 3 : 1) * cover(at, papers[n]);
                    if (cost < least) least = cost, best = at;
                }
            one.x = best.x, one.y = best.y;
            taken.push_back(rect_of(one)), plates.push_back(rect_of(one)), scene.out.push_back(one);
        }
        for (const Disc& one : discs) settle(one, plates);
        b.put(scene, marks);
        made = {b.drawn[0], b.facts, b.signs, marks};
        b.told[0] = scene.told;
    }
    for (Sprite& one : marks) out.push_back(std::move(one));
    if (const ImagePtr head = b.sign((art::Sign)((int)art::Sign::Mario + std::min<int>(b.now.character, 3)))) {
        const Spot at = k.window.at(me.x, me.y);
        Sprite one = Body::standing(head, at, size.head * unit);
        one.x = std::clamp(one.x, 0.0f, std::max(0.0f, w - one.w)), one.y = std::max(0.0f, one.y);
        for (Sprite& letter : out)
            if (letter.disc && cover(rect_of(letter), rect_of(one)) > 0.25f * letter.w * letter.h) {
                if (one.y > 0.9f * letter.h) letter.y = one.y - 0.9f * letter.h;
                else letter.x = one.x + one.w / 2 < w / 2 ? one.x + 0.9f * one.w : one.x - 0.9f * letter.w;
            }
        out.push_back(one);
    }
    return out;
}

std::vector<Sprite> LevelMap::room(float w, float h, float seconds, int which, bool large) {
    Body& b = *body_;
    const MapLevel* const level = level_of(b.facts.here);
    b.in_room.clear();
    if (!level || b.arrives || b.facts.known.empty() || !place_of(*level, b.facts.here)) return {};
    const int shown = which != kHere && known(which) ? which : b.facts.here;
    const bool is_here = shown == b.facts.here;
    const float unit = b.unit, m = kMargin * unit;
    const ChapterRoom& of = row(shown);
    if (b.of_room != shown || b.was_large != large) {
        b.of_room = shown, b.was_large = large, b.mx = -1, b.storey = -1, b.view = {}, b.before = b.last_sharp = nullptr, b.room_paper.reset(), b.lit.clear();
        for (const int one : {Body::Room, Body::Sharp}) b.drawn[one] = nullptr, b.wanted[one].reset();
    }
    const std::shared_ptr<const Live> live = b.live_of(shown);
    if (!live) return {};
    Body::Field k;
    k.w = w, k.h = h, k.unit = unit, k.tones = b.tones, k.deep = is_here && b.now.deep, k.look = live->look;
    k.at = *place_of(*level, shown);
    Paper p = paper_of(k.at);
    p.above |= k.deep;
    if (k.deep) k.at.up[0] = of.low[2], k.at.up[1] = of.high[2];
    else if (!p.above && is_here) {
        constexpr int kStep = 150;
        while (b.now.place[1] < (float)(k.at.up[0] - 30) && k.at.up[0] > of.low[1]) k.at.up[0] = (int16_t)std::max<int>(of.low[1], k.at.up[0] - kStep);
        while (b.now.place[1] > (float)k.at.up[1] && k.at.up[1] < of.high[1]) k.at.up[1] = (int16_t)std::min<int>(of.high[1], k.at.up[1] + kStep);
    }
    k.at.x = k.at.y = 0, k.at.w = (int16_t)(k.at.across[1] - k.at.across[0]), k.at.h = (int16_t)(k.at.up[1] - k.at.up[0]);
    const float wide = (float)(k.at.across[1] - k.at.across[0]);
    float fits = std::min({(w - 2 * m) / wide, (h - 2 * m) / (float)k.at.h, kRoomMost * unit});
    if (!p.above)
        for (const Facts::Way& f : b.facts.ways)
            for (const bool at_b : {false, true})
                if (const float up = (float)f.row->ends[at_b][1] - (float)k.at.up[0]; (at_b ? f.link->b : f.link->a) == shown && f.end[at_b] && f.open && up > 0) fits = std::min(fits, (h - 2 * m - (kLarge.door + kLarge.disc) * unit) / up);
    k.window.scale = std::max(fits, std::min(kRoomLeast * unit, kRoomMost * unit));
    if (!p.above && (float)k.at.h * k.window.scale < h - 2 * m) {
        const int more = (int)((h - 2 * m) / k.window.scale) - k.at.h;
        k.at.h = (int16_t)(k.at.h + more), k.at.up[1] = (int16_t)(k.at.up[1] + more);
    }
    p.at = k.at;
    const float s = k.window.scale, all_w = wide * s + 2 * m, all_h = (float)k.at.h * s + 2 * m;
    k.window.x = -m / s, k.window.y = (float)k.at.h + m / s;
    k.w = std::ceil(std::max(all_w, 1.0f)), k.h = std::ceil(std::max(all_h, 1.0f));
    k.facts.here = shown;
    k.storey = b.storey;
    if (k.deep && b.drawn[1] && b.drawn[1]->storeys) {
        const Storeys& up = *b.drawn[1]->storeys;
        const int at = up.storey(b.now.place[0] * kSmaller, b.now.place[1] * kSmaller, b.now.place[2] * kSmaller, std::max(0, b.storey), b.storey < 0 ? 0 : Storeys::kSlack);
        b.waited = at == b.storey ? 0 : b.waited + seconds;
        if (b.storey < 0 || b.waited > kStoreyWait) k.storey = b.storey = at, b.waited = 0;
    } else if (!k.deep) k.storey = b.storey = -1;
    b.order(Body::Room, k, live);
    if (!b.drawn[1]) return {};
    const Body::Drawn& d = *b.drawn[1];
    Paper seen = paper_of(d.field.at);
    seen.above |= d.field.deep;
    b.room_paper = seen;
    const Spot world = is_here ? seen.world(b.now.place[0], b.now.place[1], b.now.place[2]) : Spot{(float)seen.at.w / 2, (float)seen.at.h / 2}, at = d.field.window.at(world.x, world.y);
    b.view.least = large ? std::clamp(fits / d.field.window.scale, 0.01f, 1.0f) : 1, b.view.most = large ? std::max(2.0f, 2 * kRoomMost * unit / d.field.window.scale) : 1;
    if (b.view.w <= 0 && large && !is_here && b.begins.room == shown) {
        const MapRoom& all = *place_of(*level, shown);
        b.view.chosen = true, b.view.x = b.begins.x * (float)seen.at.w, b.view.y = b.begins.y * (float)(all.up[1] - all.up[0]);
    }
    const float quick = b.mx < 0 ? 1 : std::min(1.0f, seconds * 12);
    b.mx = lerp(b.mx < 0 ? at.x : b.mx, at.x, quick), b.my = lerp(quick == 1 ? at.y : b.my, at.y, quick);
    const auto shift = [](float middle, float field, float all) { return all <= field ? (field - all) / 2 : std::clamp(field / 2 - middle, field - all, 0.0f); };
    const Window view = b.look_at(d.field.window, d.field.w, d.field.h, w, h, {b.mx, b.my - 40 * unit}, seconds);
    const float zoom = b.view.zoom;
    const Rect under = Body::lies(d.field, view);
    const float dx = under.x, dy = under.y;
    Window win = d.field.window;
    win.scale *= zoom;
    std::vector<Sprite> out;
    if (b.before && b.fade < 1) {
        b.fade = std::min(1.0f, b.fade + seconds / kTurn);
        const Body::Field& f = b.before->field;
        out.push_back({b.before->image, shift(b.mx * zoom, w, f.w * zoom), shift(b.my * zoom, h, f.h * zoom), f.w * zoom, f.h * zoom, 1 - b.fade});
    } else b.before = nullptr;
    out.push_back({d.image, under.x, under.y, under.w, under.h, b.before ? b.fade : 1});
    b.sharpen(d.field, view, w, h, seconds, live, out);
    if (const uint32_t tone = mix(b.tones[0], b.tones[1], 0.8f); !b.mover || tone != b.mover_tone) b.mover = plain(tone), b.mover_tone = tone;
    for (size_t i = 0; is_here && i < live->shapes.size(); i++) {
        const Shape& one = *live->shapes[i];
        if (!live->moves[i] || !one.counts(d.field.deep) || !one.box.there() || one.box.low[2] > (float)of.high[2] || one.box.high[2] < (float)of.low[2]) continue;
        const Spot p0 = seen.world(one.box.low[0], one.box.low[1], one.box.low[2]), p1 = seen.world(one.box.high[0], one.box.high[1], one.box.high[2]), a = win.at(p0.x, p0.y), c = win.at(p1.x, p1.y);
        const float wide_ = std::fabs(c.x - a.x), high = std::max(6 * unit, std::fabs(c.y - a.y));
        if (wide_ >= 6 * unit) out.push_back({b.mover, dx + std::min(a.x, c.x), dy + std::min(a.y, c.y), wide_, high});
    }
    Body::Scene scene;
    b.has = 0;
    for (const Facts::Mark& one : b.facts.marks) if (one.row->room == shown) b.has |= 1u << (int)chapter_button(*one.row);
    b.stand(scene, win, kLarge, [&](int room) { return room == shown ? std::optional(seen) : std::nullopt; }, d.field.deep, is_here);
    for (const Live::Thing& t : live->things) {
        constexpr art::Sign kHelp[] = {art::Sign::Door, art::Sign::Door, art::Sign::Peg, art::Sign::Block, art::Sign::Spring, art::Sign::Cloud, art::Sign::Cloud, art::Sign::Places, art::Sign::Places};
        if (t.kind != Live::Thing::Place || t.sort < 2 || t.place[1] < kGone || (t.flag >= 0 && b.now.flag((uint32_t)t.flag)) || t.place[2] < (float)of.low[2] - 6 || t.place[2] > (float)of.high[2] + 6) continue;
        b.has |= 1u << (int)art::Sign::Places;
        const ImagePtr image = b.signs >> (int)art::Sign::Places & 1 ? b.sign(kHelp[t.sort]) : nullptr;
        if (!image) continue;
        const Spot place = seen.world(t.place[0], t.place[1], t.place[2]), on = win.at(place.x, place.y);
        scene.stands.push_back({Body::standing(image, on, kLarge.sign * unit), on.x, on.y});
        scene.stands.back().sprite.says = (int)Word::MarkUse;
    }
    const bool town = !std::strncmp(of.name, "mac_", 4);
    struct Door { Sprite sprite; std::string number; bool on; };
    std::vector<Door> doors;
    if (town && is_here)
        for (const Live::Way& one : live->ways) {
            Box box = live->box(one.shape[d.field.deep]);
            if (!box.there()) box = live->box(one.shape[!d.field.deep]);
            if (!box.there()) continue;
            const float place[3] = {box.middle(0), box.low[1], box.middle(2)};
            if (chapter_room(of.name, place) != shown) continue;
            const ChapterWay way = chapter_way(b.now, b.spoilers, b.now.room, place, one.room.c_str());
            if (!way.shown || way.text.size() != 1 || way.text[0] > '9') continue;
            const Spot spot = seen.world(place[0], place[1], place[2]), on = win.at(spot.x, spot.y);
            static const ChapterLink kDoor{ChapterLink::Door};
            doors.push_back({Body::standing(b.mouth_of(kDoor, kLarge.door * unit, false, false), on, 0.8f * kLarge.door * unit), way.text, false});
            doors.back().sprite.says = (int)Word::MarkChapter;
        }
    if (!doors.empty() && b.facts.goal == shown && b.now.story > 10) std::ranges::max_element(doors, {}, &Door::number)->on = true;
    side_by_side(scene.stands, under.w);
    std::vector<Rect> taken;
    std::optional<Sprite> title;
    if (const std::string text = b.label(shown); !text.empty()) title = b.plate(text, 6 * unit, 6 * unit, kLarge.plate * unit, b.facts.goal == shown), taken.push_back({title->x - dx, title->y - dy, title->w, title->h});
    for (const Placed& one : scene.stands) if (!one.door && !one.walks) taken.push_back(rect_of(one.sprite));
    for (const Door& one : doors) {
        out.push_back(one.sprite);
        if (one.on) out.back().image = b.mouth_of({ChapterLink::Door}, kLarge.door * unit, true, false);
        const float tall = 0.9f * kLarge.plate * unit;
        scene.out.push_back(b.plate(one.number, one.sprite.x + (one.sprite.w - tall) / 2, one.sprite.y - tall, tall, one.on)), scene.out.back().says = (int)Word::MarkChapter, taken.push_back(rect_of(scene.out.back()));
    }
    const float gap = 3 * unit;
    std::vector<const Placed*> ends;
    for (const Placed& one : scene.stands) if (one.door) ends.push_back(&one);
    std::ranges::stable_sort(ends, {}, [](const Placed* one) { return one->x; });
    for (const Placed* one : ends) {
        const Facts::Way& f = b.facts.ways[(size_t)one->way];
        scene.told += std::string(" ") + (f.open ? "" : "shut ") + (f.on ? "^" : "") + row(f.link->a).name + ">" + (f.link->b < 0 ? "out" : row(f.link->b).name) + (f.open ? f.row->letter : "");
        if (!f.open) continue;
        const float door_x = one->sprite.x + one->sprite.w / 2 + dx, door_y = one->sprite.y + one->sprite.h / 2 + dy;
        if (!f.on && (door_x < 0 || door_x > w || door_y < 0 || door_y > h)) continue;
        const int other = one->at_b ? f.link->a : f.link->b;
        const std::string text = f.link->a == f.link->b || (one->at_b && f.link->what & ChapterLink::OneWay) ? std::string() : other < 0 ? b.name_of(f.link->out) : [&] { const std::string t = chapter_written(one->at_b ? f.link->b : f.link->a, other, b.now); return t.starts_with("place_") || t.starts_with("room_") || t.starts_with("dungeon_") || t.starts_with("in_") ? b.name_of(t) : t; }();
        std::vector<Sprite> parts;
        const auto same = [&](const Placed* o) { return o != one && o->x < one->x && one->x - o->x < (f.link->a == f.link->b ? 0.3f : 2) * kLarge.disc * unit && !std::strcmp(b.facts.ways[(size_t)o->way].row->letter, f.row->letter); };
        if (f.row->letter[0] && std::ranges::none_of(ends, same)) parts.push_back(b.disc(f, 0, 0, kLarge.disc * unit));
        if (!text.empty()) parts.push_back(b.plate(door_x < 0 ? "\u00AB " + text : door_x > w ? text + " \u00BB" : text, 0, 0, kLarge.plate * unit, f.on)), parts.back().says = Body::says(f);
        if (parts.empty()) continue;
        float across = -gap;
        for (const Sprite& q : parts) across += q.w + gap;
        const float high = kLarge.disc * unit, mid = one->sprite.x + one->sprite.w / 2;
        float least = std::numeric_limits<float>::max();
        Rect best;
        const float left = -dx + gap, right = -dx + w - gap, top = -dy + gap, low = -dy + h - gap;
        for (int up = 0; up < 6; up++)
            for (const float aside : {0.0f, -0.25f, 0.25f, -0.5f, 0.5f}) {
                const bool level = up >= 4;
                if (level && aside != 0) continue;
                const float x = level ? up == 4 ? one->sprite.x - across - gap : one->sprite.x + one->sprite.w + gap : std::clamp(mid - across / 2 + aside * across, left, std::max(left, right - across));
                const float beside = level ? one->sprite.y + (one->sprite.h - high) / 2 : one->sprite.y - (high + gap) * (float)(up + 1) + gap;
                const float y = f.on ? std::clamp(beside, top, std::max(top, low - high)) : beside;
                const Rect r{x, y, across, high};
                float cost = 0.02f * across * high * (float)up + 0.01f * std::fabs(x + across / 2 - mid) * high + (x < left || x + across > right ? kMost : 0) + (y < top ? 3 * (top - y) * across : 0) + (y + high > low ? 3 * (y + high - low) * across : 0);
                for (const Rect& o : taken) cost += 2 * cover(r, o);
                for (const Placed* o : ends) cost += o == one ? 0 : 1.5f * cover(r, rect_of(o->sprite));
                if (cost < least) least = cost, best = r;
            }
        taken.push_back(best);
        for (float x = best.x; Sprite& q : parts) q.x = x, q.y = best.y + (best.h - q.h) / 2, x += q.w + gap, scene.out.push_back(q);
    }
    for (Placed& one : scene.stands) one.x += dx, one.foot += dy, one.sprite.x += dx, one.sprite.y += dy;
    const size_t from = out.size() - doors.size();
    for (size_t i = from; i < out.size(); i++) out[i].x += dx, out[i].y += dy;
    for (Sprite& one : scene.out) one.x += dx, one.y += dy;
    b.put(scene, out);
    b.light(out);
    if (title) out.push_back(*title);
    if (const ImagePtr head = is_here ? b.sign((art::Sign)((int)art::Sign::Mario + std::min<int>(b.now.character, 3))) : nullptr) {
        Sprite one = Body::standing(head, {dx + b.mx * zoom, dy + b.my * zoom}, kLarge.head * unit);
        one.x = std::clamp(one.x, 0.0f, std::max(0.0f, w - one.w)), one.y = std::clamp(one.y, 0.0f, std::max(0.0f, h - one.h));
        one.says = (int)Word::KeyHere;
        out.push_back(one);
    }
    b.in_room = out;
    b.told[1] = scene.told;
    return out;
}

std::string LevelMap::describe() const {
    const Body& b = *body_;
    std::string out = "room" + b.told[1] + " | level" + b.told[0];
    for (const Facts::Way& f : b.facts.ways) out += std::string(" ") + (f.open ? "" : "shut ") + (f.on ? "^" : "") + row(f.link->a).name + ">" + (f.link->b < 0 ? "out" : row(f.link->b).name) + (f.open ? f.row->letter : "");
    return out;
}

}
