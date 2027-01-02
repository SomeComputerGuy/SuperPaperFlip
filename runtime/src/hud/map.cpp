// SPDX-License-Identifier: MPL-2.0
#include "map.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>

#include "chapter.h"
#include "side_view.h"
#include "work.h"

namespace hud {

namespace {

constexpr float kLost = -1e9f, kPin = 34, kHeadTall = 60, kHeadUp = 30, kHead = 25, kSignTall = 54, kFadeEdge = 60, kTextTall = 34, kNumbered = 0.66f, kInside = 6, kApart = 4;
constexpr float kStoreyFade = 0.35f, kStoreyWait = 0.25f, kFaint = 0.35f, kSure = 2, kFoot = 0.4f, kGone = -900;
constexpr size_t kKept = 4;  // from the side and from above, and one more of each: another storey, or how it was before something moved
constexpr uint32_t kWhite = 0xFFFFFF;

enum Icon : int { kPipe = art::kSigns, kUp, kDown, kLift, kHole, kWarp, kIcons };
using Icons = std::array<ImagePtr, kIcons>;

// Rooms whose shapes are no place to walk in, or whose map would tell too much
bool has_map(std::string_view room) {
    for (const std::string_view no : {"bos_", "an3_16", "mac_22", "aa", "mg"})
        if (room.starts_with(no)) return false;
    return !room.empty();
}

void rectangle(Outline& to, float x, float y, float w, float h) {
    to.push_back({{x, x + w, x + w}, {y, y, y + h}});
    to.push_back({{x, x + w, x}, {y, y + h, y + h}});
}

ImagePtr pipe() {
    Raster to(120, 130);
    Outline lip, tube, light;
    rectangle(tube, 22, 40, 76, 86), rectangle(lip, 8, 8, 104, 36), rectangle(light, 20, 14, 14, 24), rectangle(light, 34, 48, 12, 74);
    for (const Outline& s : {tube, lip}) to.fill(to.mask(s, 4), 0x1C4A20), to.fill(to.mask(s), 0x3F9A46);
    to.fill(to.mask(light), 0x9CDC96);
    return to.take();
}

// The plate of a lift with an arrow for each way that it goes
ImagePtr lift(bool up, bool down) {
    Raster to(100, 130);
    Outline plate, arrows;
    rectangle(plate, 6, 6, 88, 118);
    if (up && down) arrows = {{{50, 84, 16}, {14, 56, 56}}, {{50, 84, 16}, {116, 74, 74}}};
    else if (up) arrows = {{{50, 88, 12}, {16, 64, 64}}}, rectangle(arrows, 36, 60, 28, 52);
    else arrows = {{{50, 88, 12}, {114, 66, 66}}}, rectangle(arrows, 36, 18, 28, 52);
    to.fill(to.mask(plate, 5), 0x1E3350), to.fill(to.mask(plate), 0x4C78B4), to.fill(to.mask(arrows), kWhite);
    return to.take();
}

ImagePtr door() {
    Raster to(100, 130);
    Outline frame, leaf, knob;
    rectangle(frame, 6, 6, 88, 118), rectangle(leaf, 20, 20, 60, 104), rectangle(knob, 62, 68, 10, 14);
    to.fill(to.mask(frame), 0x4A2C18), to.fill(to.mask(leaf), 0xF4C46A), to.fill(to.mask(knob), 0x4A2C18);
    return to.take();
}

// Something to be drawn into, or with an arrow to fall into
ImagePtr hole(bool falls) {
    Raster to(130, 130);
    Outline rim, dark, arrow{{{65, 97, 33}, {104, 66, 66}}};
    constexpr int n = 40;
    for (int i = 0; i < n; i++) {
        const float a = 6.2831853f * (float)i / n, b = 6.2831853f * (float)(i + 1) / n;
        for (const auto& [shape, r] : {std::pair{&rim, 60.0f}, {&dark, 48.0f}}) shape->push_back({{65, 65 + r * std::cos(a), 65 + r * std::cos(b)}, {65, 65 + r * std::sin(a), 65 + r * std::sin(b)}});
    }
    rectangle(arrow, 52, 28, 26, 42);
    to.fill(to.mask(rim), 0x8C7CC8), to.fill(to.mask(dark), 0x241C40);
    if (falls) to.fill(to.mask(arrow), kWhite);
    return to.take();
}

// Ways that are no row in one of the game's tables: a script waits for the player at this shape. `to` with a part behind it where the room itself goes on.
// Without those that are a trap or a secret, and without doors that only a scene uses.
constexpr struct { const char *room, *flat, *deep; int icon; const char* to; } kScripted[] = {  // `to`: a message, or a room
    {"mac_02", "A2_tou_doa", "A3_tou_doa", kUp, "place_town_tw"}, {"mac_02", "A2_sui_03", "A3_sui_03", kDown, "place_town_02"},  // the lift of the tower
    {"mac_12", "A2_tou_doa", "A3_tou_doa", kUp, "place_town_ura_tw"}, {"mac_12", "A2_sui_03", "A3_sui_03", kDown, "place_town_ura_02"},
    // the gate and the passages to the outskirts: of two rows with one shape it is the one that leads where the player is not
    {"mac_02", "A2_mon", "A3_mon", 0, "place_town_02_out"}, {"mac_02", "A2_mon", "A3_mon", 0, "place_town_02"}, {"mac_12", "A2_hasi_yuka", "A3_hashihashi", 0, "place_town_ura_02_out"}, {"mac_12", "A2_hasi_yuka", "A3_hashihashi", 0, "place_town_ura_02"},
    {"mac_05", "A2_hasi", "A3_hasi", 0, "place_town_b2_out"}, {"mac_05", "A2_hasi", "A3_hasi", 0, "place_town_b2"}, {"mac_15", "A2_hasi", "A3_hasi", 0, "place_town_ura_b2_out"}, {"mac_15", "A2_hasi", "A3_hasi", 0, "place_town_ura_b2"},
    {"he2_03", "A2D_doa_0_h", "", 0, "he2_04"}, {"he2_03", "A2D_doa_5_h", "", 0, "he2_05"}, {"he2_04", "A2D_doa_1_N", "A3D_doa_0_N", 0, "he2_03"}, {"he2_05", "A2D_doa_1_N", "A3D_doa_1_N", 0, "he2_03"},
    {"gn2_02", "A2_hai_yama_01", "", kHole, "gn2_06"}, {"gn3_15", "A2_hasigo", "", kUp, "gn3_16"}, {"ta1_01", "A2D_idou", "A3D_idou", kHole, "ta1_03"}, {"ta4_04", "A2D_d_ana_1", "", kHole, ""}, {"ta4_04", "A2D_d_ana_2", "", kHole, ""},
    {"ta4_11", "A2D_E_doa_01", "A3D_E_doa_01", kUp, "ta4_11"}, {"ta4_11", "A2D_E_doa_02", "A3D_E_doa_02", kDown, "ta4_11"}, {"sp3_05", "A2D_doa_01", "", 0, ""}, {"mi3_01", "A2_kinko_doa", "", 0, ""},
    {"gn3_11", "A2_truck_hon", "", 0, ""}, {"gn3_12", "A2_truck_hon", "", 0, ""}, {"gn3_13", "A2_truck_hon", "", 0, ""}};
// The holes between the worlds in space lie in many rooms under names of one kind.
bool is_hole(std::string_view room, std::string_view shape) { return (room.starts_with("sp1_") || room.starts_with("sp3_")) && (shape.starts_with("A2D_BH") || shape.starts_with("A2D_h_BH")); }

ImagePtr plain(uint32_t rgb) { return std::make_shared<Image>(1, 1, std::vector<uint8_t>{(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb, 255}); }

// Paper that gets lighter towards one side: over what goes on beyond the map's field
ImagePtr edge(int side) {
    constexpr int n = 32;
    const bool across = side < 2;
    std::vector<uint8_t> p;
    for (int i = 0; i < n; i++) {
        const float t = 1 - ((side & 1 ? n - 1 - i : i) + 0.5f) / n, a = t * t * (3 - 2 * t);
        for (const uint32_t c : {kPaper >> 16 & 255, kPaper >> 8 & 255, kPaper & 255, 255u}) p.push_back((uint8_t)std::lround((float)c * a));
    }
    return std::make_shared<Image>(across ? n : 1, across ? 1 : n, std::move(p));
}

struct View {  // a drawn map
    uint64_t look = 0, depth = 0;
    bool deep = false, turned = false;
    Ground ground;
    std::shared_ptr<const Storeys> storeys;
    RoomPlan plan;
    Rect extent;
    bool hides(float x, float y, float z) const;
    bool floor_between(float x, float above, float below) const;  // in the side view: is there ground that one stands on?
};

// Where doors are in the walls or in the ceiling, high above all ground, the field is as high as the room
Rect with_walls(const Ground& ground, const Rect& e, const std::vector<float>& ways) {
    constexpr float kHigh = 15;
    if (std::ranges::none_of(ways, [&](float one) { return one < e.y - kHigh; })) return e;
    float top = e.y;
    for (size_t i = 0; i < ground.kinds.size(); i++) {
        const float* f = &ground.floor[9 * i];
        if (std::max({f[0], f[3], f[6]}) >= e.x && std::min({f[0], f[3], f[6]}) <= e.right()) top = std::min({top, f[2], f[5], f[8]});
    }
    for (const float one : ways) top = std::min(top, one);
    return {e.x, top, e.w, e.bottom() - top};
}

// Is it in a part of the room that is drawn pale?
bool View::hides(float x, float y, float z) const {
    if (deep) return storeys->hides(plan, x, y, z);
    float best = kMost;
    bool other = false;
    for (size_t i = 0; i < ground.kinds.size(); i++) {
        const float* f = &ground.floor[9 * i];
        if (ground.kinds[i] == Obstacle || std::min({f[0], f[3], f[6]}) > x || std::max({f[0], f[3], f[6]}) < x) continue;
        const bool pale = plan.fate[i] == Storeys::Other;
        const float below = std::min({f[2], f[5], f[8]}) - z + (pale ? 1 : 0);  // of two at nearly the same height the player's own counts
        if (below < -1.5f || below > best) continue;
        best = below, other = pale;
    }
    return other;
}

bool View::floor_between(float x, float above, float below) const {
    for (size_t i = 0; i < ground.kinds.size(); i++) {
        const float* f = &ground.floor[9 * i];
        if (ground.kinds[i] == Obstacle || ground.kinds[i] == Ladder || ground.kinds[i] == Water || plan.fate[i] == Storeys::Other || std::min({f[0], f[3], f[6]}) > x || std::max({f[0], f[3], f[6]}) < x) continue;
        if (const float top = std::min({f[2], f[5], f[8]}); top > above && top < below) return true;
    }
    return false;
}

struct Point { float x, y, z; };
Point on_map(bool deep, bool turned, const float (&p)[3]) {
    const float side = turned ? -kSmaller : kSmaller;
    return deep ? Point{p[0] * side, p[1] * kSmaller, p[2] * side} : Point{p[0] * side, 0, -p[1] * kSmaller};
}

struct Want {
    int icon;
    float place[3];
    std::string figure, text;
    bool operator==(const Want&) const = default;
};

struct Marker {
    ImagePtr icon;
    float x = 0, y = 0, tall = 0, reach = 0, shown_x = kLost, shown_y = 0, strength = 1;
    int n = 1, storey = 0, kind = 0;  // kind: of the icons
    bool faint = false, numbered = false;  // numbered: one of the doors of the chapters, side by side
    std::string text;  // what it leads to
    Point from{};  // where it is in the room
    bool way() const { return !kind || kind >= art::kSigns; }
    float wide() const { return tall * (float)icon->w / (float)icon->h; }
};

static_assert((int)art::Sign::Door == 0);
// Which button shows or hides it; 0: none
int kind_of(const Marker& k) { return k.kind >= art::kSigns ? 0 : (int)art::group((art::Sign)k.kind); }

float covered(const Marker& o, float x, float y, float wide, float tall) {
    const float w = std::min(o.x + o.wide() / 2, x + wide / 2) - std::max(o.x - o.wide() / 2, x - wide / 2), h = std::min(o.y + o.tall / 2, y + tall / 2) - std::max(o.y - o.tall / 2, y - tall / 2);
    return w <= 0 || h <= 0 ? 0 : 100 * w * h / std::min(wide * tall, o.wide() * o.tall);
}
float slide(float at, float room) { return room <= 0 ? room / 2 : std::clamp(at, 0.0f, room); }
float within(float v, float edge, float room) { return std::max(edge, std::min(room - edge, v)); }

}  // namespace

struct RoomMap::Page {
    Icons icons{};
    std::function<art::Picture(const std::string&)> figure_of;
    Words words_of;
    std::unordered_map<std::string, ImagePtr> figures;  // of the people; null: not drawn yet
    ImagePtr person(const std::string& figure);
    std::array<ImagePtr, 4> edges{edge(0), edge(1), edge(2), edge(3)};
    ImagePtr mover;
    uint32_t mover_tone = 0;

    char room[32] = {};
    std::shared_ptr<const Live> live;
    State now{};
    float w = 0, h = 0, unit = 0;
    Tones tones{};
    std::shared_ptr<const View> view, before;
    std::deque<std::shared_ptr<const View>> kept;  // the last ones, the newest first
    int drawn = 0;
    uint32_t entered = 0;  // times: a drawing for an earlier room or size is of no use
    bool building = false, off_map = false;
    bool whole = false;
    uint32_t signs = ~0u;
    int spoilers = 0;
    bool hidden(const Marker& k) const {
        return kind_of(k) > 0 && !(signs >> kind_of(k) & 1);
    }
    bool beside = false;  // the sign of the door that the player is at stands beside them, not under them
    float raised = 0;  // how much higher than usual the player's head is
    float zoom = 1;  // below 1 while the whole room is seen
    float fade = 1, waited = 0, astray = 0, mx = kLost, mz = 0;
    int storey = 0;
    std::vector<Want> wanted;
    std::shared_ptr<const View> marked;
    std::vector<Marker> markers, people;
    size_t people_shown = 0;
    std::shared_ptr<const Live> peopled;
    Work work{"level map"};  // the last one: its thread ends before anything else goes

    void enter(const char* name);
    void look(float seconds);
    void show_storey(int to);
    void keep(const std::shared_ptr<const View>& v);
    void stand(std::shared_ptr<const View> v);
    void build(std::shared_ptr<const View> same, int to);
    std::vector<Want> wants(bool persons, bool deep) const;
    void mark();
    void meet();
    void place(float seconds);
    std::vector<Sprite> draw(float seconds);
    bool is_chapter(const std::string& text) const { return !strncmp(room, "mac_", 4) && text.size() == 1 && text[0] <= '9'; }
    Point player() const { return on_map(view->deep, view->turned, now.place); }
    float above(float x, float y, float wide, float tall) const;
    int storey_of(const View& v, const Point& p) const { return v.deep ? v.storeys->storey(p.x, p.y, p.z, 0, 0) : 0; }
};

void RoomMap::Page::enter(const char* name) {
    entered++;
    memset(room, 0, sizeof room);
    strncpy(room, name, sizeof room - 1);
    live = peopled = nullptr, view = before = nullptr, now = {}, kept.clear();
    building = off_map = false, fade = 1, waited = astray = 0, mx = kLost, raised = 0, storey = 0;
    wanted.clear(), markers.clear(), people.clear(), people_shown = 0, marked = nullptr;
    if (figures.size() > 60) figures.clear();
}

// The map of how it is now, from the player's storey or from another one: a kept one, or one that is drawn.
void RoomMap::Page::show_storey(int to) {
    const Point p = on_map(now.deep, now.turned, now.place);
    const uint64_t depth = now.deep ? 0 : depth_key(*live, now.place[2]);
    std::shared_ptr<const View> same;  // the same ground
    for (const auto& v : kept) {
        if (v->deep != now.deep || v->turned != now.turned || v->look != live->look || v->depth != depth) continue;
        if (!same) same = v, to = to < 0 ? v->storeys->storey(p.x, p.y, p.z, 0, 0) : to;
        if (v->plan.storey == to) return stand(v);
    }
    build(std::move(same), to);
}

void RoomMap::Page::keep(const std::shared_ptr<const View>& v) {
    std::erase(kept, v);
    kept.push_front(v);
    if (kept.size() > kKept) kept.pop_back();
}

void RoomMap::Page::stand(std::shared_ptr<const View> v) {
    keep(v);
    storey = v->plan.storey, waited = 0;
    // A view that becomes another one without anything to see stays away; so does the first one.
    before = v->plan.image && view && view->plan.image ? view : nullptr;
    fade = before ? 0 : 1;
    if (!view || view->deep != v->deep || view->turned != v->turned || view->plan.scale != v->plan.scale || view->plan.x != v->plan.x || view->plan.z != v->plan.z) mx = kLost, people_shown = 0;
    view = std::move(v), peopled = nullptr;
}

void RoomMap::Page::build(std::shared_ptr<const View> same, int to) {
    building = true, drawn++;
    // The field stays where it is when something of the room changes.
    const auto last = std::ranges::find(kept, std::pair(now.deep, now.turned), [](const auto& v) { return std::pair(v->deep, v->turned); });
    const std::optional<Rect> was = last != kept.end() ? std::optional((*last)->extent) : std::nullopt;
    std::vector<Stand> stands;  // over a way there has to be room for the head of who is at it
    std::vector<float> ways;    // how high they are
    for (const Want& one : wants(false, now.deep)) {
        const Point at = on_map(now.deep, now.turned, one.place);
        stands.push_back({at.x, at.z, (kSignTall + 2 * kInside) * unit});
        if (one.icon == (int)art::Sign::Door || one.icon >= art::kSigns) ways.push_back(at.z);
        if (is_chapter(one.text)) stands.back().tall += (kHeadTall - (1 - kNumbered) * kSignTall) * unit;
    }
    work.run([this, live = live, s = now, was, stands = std::move(stands), ways = std::move(ways), to, entry = entered, w = w, h = h, unit = unit, tones = tones, same = std::move(same)]() -> std::function<void()> {
        auto v = std::make_shared<View>();
        v->look = live->look, v->deep = s.deep, v->turned = s.turned, v->depth = s.deep ? 0 : depth_key(*live, s.place[2]);
        std::vector<uint8_t> fate;
        if (same && s.deep) {
            v->ground = same->ground, v->storeys = same->storeys;
        } else {
            v->ground = s.deep ? ground_from_above(*live) : side_view(*live, s.place[2], fate);
            if (s.turned) turn_round(v->ground, s.deep);
            v->storeys = s.deep ? std::make_shared<const Storeys>(v->ground) : std::make_shared<const Storeys>();
        }
        v->extent = extent(v->ground);
        if (!s.deep && v->extent.w > 0) v->extent = with_walls(v->ground, v->extent, ways);
        if (was && was->w > 0 && v->extent.w > 0) {
            const float x = std::min(was->x, v->extent.x), y = std::min(was->y, v->extent.y);
            v->extent = {x, y, std::max(was->right(), v->extent.right()) - x, std::max(was->bottom(), v->extent.bottom()) - y};
        }
        const Point p = on_map(s.deep, s.turned, s.place);
        v->plan.storey = !s.deep ? 0 : to >= 0 ? std::min(to, (int)v->storeys->cuts().size()) : v->storeys->storey(p.x, p.y, p.z, 0, 0);
        if (v->extent.w > 0) v->plan = room_plan(v->ground, v->extent, *v->storeys, v->plan.storey, s.deep ? nullptr : &fate, tones, w, h, unit, stands);
        return [this, v, entry] {
            if (entry != entered) return;
            building = false;
            if (view && (v->deep != now.deep || v->turned != now.turned)) keep(v);  // meanwhile the player turned back
            else stand(v);
        };
    });
}

void RoomMap::Page::look(float seconds) {
    if (fade < 1 && (fade = std::min(1.0f, fade + seconds / kStoreyFade)) == 1) before = nullptr;
    if (!live || building || fade < 1) return;
    if (!view || view->look != live->look || view->deep != now.deep || view->turned != now.turned || (!now.deep && view->depth != depth_key(*live, now.place[2]))) return show_storey(-1);
    if (!view->deep || view->storeys->cuts().empty()) return;
    const Point p = player();
    const int at = view->storeys->storey(p.x, p.y, p.z, storey, Storeys::kSlack);
    waited = at == storey ? 0 : waited + seconds;
    if (waited >= kStoreyWait) show_storey(at);
}

// What each of the game's services is, by its own number: the board over its door, or who stands there
int service(int sort) {
    using enum art::Sign;
    switch (sort) {
        case 0: case 1: return (int)Inn;
        case 2: return (int)Fortune;
        case 3: case 4: return (int)Bar;
        case 8: case 9: return (int)Cook;
        case 10: case 11: return (int)Cards;
        default: return (int)Shop;
    }
}
bool has_board(int sort) { return sort < 7 || (sort >= 8 && sort <= 11) || sort == 16; }  // not the charms, the map shop, the two who travel and the music

// Persons move, all else stands. Of the persons only who the player needs now: nobody opens the map for a townsman.
std::vector<Want> RoomMap::Page::wants(bool persons, bool deep) const {
    using Way = Live::Way;
    using Thing = Live::Thing;
    std::vector<Want> out;
    const auto put = [&](int icon, const float (&p)[3], const std::string& figure = {}, const std::string& text = {}) {
        if (p[1] > kGone) out.push_back({icon, {std::round(p[0]), std::round(p[1]), std::round(p[2])}, figure, text});
    };
    const auto at = [&](const std::string (&shape)[2]) {
        const Box b = live->box(shape[deep]);
        return b.there() ? b : live->box(shape[!deep]);
    };
    // The ways first: what comes later gives way where it is narrow
    if (!persons) {
        for (const Way& w : live->ways) {
            const Box b = at(w.shape);
            if (!b.there() || (w.room == room && w.to == w.name)) continue;  // one comes out of it, nobody goes in
            int icon = w.kind == Way::Door ? (int)art::Sign::Door : w.kind == Way::Pipe ? (int)kPipe : (int)kLift;
            if (w.kind == Way::Lift) {
                int up = chapter_floor(room, w.room.c_str());
                for (const Way& o : live->ways)
                    if (const Box other = at(o.shape); w.room == room && o.kind == Way::Lift && o.name == w.to && other.there()) up = other.low[1] > b.low[1] ? 1 : -1;
                icon = up > 0 ? (int)kUp : up < 0 ? (int)kDown : (int)kLift;
            }
            const float place[3] = {b.middle(0), b.low[1], b.middle(2)};
            if (ChapterWay way = chapter_way(now, spoilers, room, place, w.room.c_str()); way.shown) put(icon, place, {}, way.text);
        }
        const std::string here = chapter_title(room, now.place);
        for (size_t i = 0; i < std::size(kScripted); i++) {
            const auto& w = kScripted[i];
            if (strcmp(w.room, room)) continue;
            const bool first = i + 1 < std::size(kScripted) && !strcmp(w.room, kScripted[i + 1].room) && !strcmp(w.flat, kScripted[i + 1].flat), second = i && !strcmp(w.room, kScripted[i - 1].room) && !strcmp(w.flat, kScripted[i - 1].flat);
            if ((first && here == w.to) || (second && here != kScripted[i - 1].to)) continue;
            const Box b = at({w.flat, w.deep});
            if (!b.there()) continue;
            const float place[3] = {b.middle(0), b.low[1], b.middle(2)};
            if (ChapterWay way = w.to[0] ? chapter_way(now, spoilers, room, place, w.to) : ChapterWay{true, {}}; way.shown) put(w.icon, place, {}, way.text);
        }
        for (const auto& shape : live->shapes)
            if (is_hole(room, shape->name) && shape->on && shape->box.there()) {
                const float place[3] = {shape->box.middle(0), shape->box.middle(1), shape->box.middle(2)};
                if (ChapterWay way = chapter_way(now, spoilers, room, place, nullptr); way.shown) put(kWarp, place, {}, way.text);
            }
    }
    for (const Thing& t : live->things) {
        if ((t.kind == Thing::Person) != persons || (t.flag >= 0 && now.flag((uint32_t)t.flag))) continue;
        if (persons) {
            if (chapter_person(room, t.name, now)) put((int)art::Sign::People, t.place, t.figure);
            continue;
        }
        constexpr art::Sign kPlaces[] = {art::Sign::Lock, art::Sign::Goal, art::Sign::Peg, art::Sign::Block, art::Sign::Spring, art::Sign::Cloud, art::Sign::Cloud, art::Sign::Places, art::Sign::Places};  // Addresses::places
        constexpr art::Sign kSign[] = {art::Sign::People, art::Sign::Shop, art::Sign::Things, art::Sign::Save, art::Sign::Places, art::Sign::Things};  // Thing::Kind
        if (t.kind == Thing::Keeper) put(service(t.sort), t.place, has_board(t.sort) ? std::string() : t.figure);
        else put((int)(t.kind == Thing::Place ? kPlaces[t.sort] : kSign[t.kind]), t.place);
    }
    return out;
}

void RoomMap::Page::mark() {
    std::vector<Want> all = wants(false, view->deep);
    if (marked == view && all == wanted) return;
    std::vector<Marker> old;
    if (marked == view) old.swap(markers);
    wanted = std::move(all), marked = view;
    markers.clear();
    const RoomPlan& p = view->plan;
    const float w = (float)p.image->w, h = (float)p.image->h, each = kSignTall * unit, edge = kInside * unit;
    for (const Want& one : wanted) {
        const ImagePtr icon = one.figure.empty() ? icons[(size_t)one.icon] : person(one.figure);
        if (!icon) continue;
        const float tall = each * even(*icon) * (is_chapter(one.text) ? kNumbered : 1);  // the doors of the chapters stand side by side
        const Point at = on_map(view->deep, view->turned, one.place);
        Marker k;
        k.icon = icon, k.kind = one.icon, k.text = one.text, k.numbered = is_chapter(one.text), k.tall = tall, k.reach = tall / 2;
        const float half = k.wide() / 2, x = within(p.px(at.x), half + edge, w), y = within(p.py(at.z) - kFoot * tall, tall / 2 + edge, h);
        constexpr float kWide = 12;  // a door is ten wide: what is farther away is another one
        k.from = at;
        const auto same = std::ranges::find_if(markers, [&](const Marker& o) { return o.icon == k.icon && o.text == k.text && std::hypot(o.x - x, o.y - y) < tall * 0.8f && (!k.way() || std::hypot(o.from.x - at.x, o.from.z - at.z) < kWide); });
        if (same != markers.end()) {
            same->n += !k.way();  // a way in beside the way out is one way
            continue;
        }
        float least = kMost;
        // Seen from the side below is the ground, or under it: there it goes up or a little aside, and rather covers a little of another one than that it leaves its floor.
        constexpr float kFlat[][2] = {{0, 0}, {-0.5f, 0}, {0.5f, 0}, {0, -0.5f}, {-1, 0}, {1, 0}, {0, -1}, {-0.5f, -1}, {0.5f, -1}, {0, -1.5f}, {0, -2}}, kDeep[][2] = {{0, 0}, {0, -1}, {0, 1}, {-1, 0}, {1, 0}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}, {0, -2}, {0, 2}, {-2, 0}, {2, 0}};
        const auto spots = view->deep ? std::span<const float[2]>(kDeep) : std::span<const float[2]>(kFlat);
        for (size_t turn = 0; turn < spots.size(); turn++) {
            const float try_x = x + spots[turn][0] * tall, try_y = y + spots[turn][1] * tall;
            if (turn && (try_x < half + edge || try_y < tall / 2 + edge || try_x > w - half - edge || try_y > h - tall / 2 - edge)) continue;
            float cost = view->deep ? (float)turn : 20 * (std::fabs(spots[turn][0]) + std::fabs(spots[turn][1]));  // in hundredths of a sign covered
            for (const Marker& o : markers) {
                cost += covered(o, try_x, try_y, k.wide(), tall);
                if (!o.numbered || k.numbered) continue;
                Marker number = o;  // it stands at the foot of its door
                number.y += number.tall;
                cost += covered(number, try_x, try_y, k.wide(), tall);
            }
            if (cost >= least) continue;
            least = cost, k.x = try_x, k.y = try_y;
        }
        k.faint = view->hides(at.x, at.y, at.z);
        k.strength = k.faint ? kFaint : 1;
        for (const Marker& o : old)
            if (o.icon == k.icon && std::hypot(o.x - k.x, o.y - k.y) < kPin * unit) k.shown_x = o.shown_x, k.shown_y = o.shown_y, k.strength = o.strength;
        markers.push_back(k);
    }
}

// Everybody as they look in the game; for who has no figure that can be read a man of the town stands.
ImagePtr RoomMap::Page::person(const std::string& figure) {
    if (figure.empty() || !figure_of) return icons[(size_t)art::Sign::People];
    const auto [known, is_new] = figures.try_emplace(figure);
    if (is_new)
        work.run([this, figure]() -> std::function<void()> {
            ImagePtr one = image_of(figure_of(figure));
            if (one) one = rimmed(one, (float)one->h / 22);
            return [this, figure, one] { figures[figure] = one ? one : icons[(size_t)art::Sign::People], peopled = nullptr, marked = nullptr; };
        });
    return known->second;
}

void RoomMap::Page::meet() {
    const size_t was = people_shown;
    people_shown = 0;
    const RoomPlan& p = view->plan;
    const float w = (float)p.image->w, h = (float)p.image->h, tall = kSignTall * unit, edge = kInside * unit;
    for (const Want& one : wants(true, view->deep)) {
        const ImagePtr icon = person(one.figure);
        if (!icon) continue;
        const Point at = on_map(view->deep, view->turned, one.place);
        const float px = p.px(at.x), py = p.py(at.z), x = within(px, tall * (float)icon->w / (float)icon->h / 2 + edge, w), y = within(py - kFoot * tall, tall / 2 + edge, h);
        const bool faint = px < 0 || px > w || py < 0 || py > h || view->hides(at.x, at.y, at.z);
        if (people_shown == people.size()) people.emplace_back();
        Marker& k = people[people_shown++];
        if (people_shown > was || std::hypot(k.x - x, k.y - y) > 80 * unit) k.shown_x = kLost, k.strength = faint ? kFaint : 1;
        k.icon = icon, k.kind = one.icon, k.faint = faint, k.tall = tall, k.reach = tall * 0.45f, k.x = x, k.y = y;
    }
}

// Who is at a door or a lift stands over its sign, so that one sees at which: the height for somebody of this size who would cover one.
float RoomMap::Page::above(float x, float y, float wide, float tall) const {
    float to = y;
    for (const Marker& k : markers)
        if (k.way() && !k.faint && std::fabs(k.x - x) < (k.wide() + wide) / 2 && std::fabs(k.y - y) < (k.tall + tall) / 2) to = std::min(to, k.y - (k.tall + tall) / 2 - 2 * unit);
    return to;
}

// Signs keep clear of the player and of each other, and go there smoothly.
void RoomMap::Page::place(float seconds) {
    const RoomPlan& p = view->plan;
    const float w = (float)p.image->w, h = (float)p.image->h, edge = kInside * unit, hx = mx, usual = mz - kHeadUp * unit;
    if (mx != kLost) {
        float to = view->deep ? 0 : std::max(0.0f, usual - std::max(kHeadTall / 2 * unit + edge, above(mx, usual, 0.8f * kHeadTall * unit, kHeadTall * unit)));
        // Never so high that it would stand on the next floor: there the door's sign steps aside
        const Point at = player();
        if ((beside = to > 0 && view->floor_between(at.x, at.z - (to + kHeadTall * 0.5f * unit) / p.scale, at.z - 1))) to = 0;
        raised = lerp(raised, to, std::min(1.0f, seconds * 12));
    }
    const float hy = usual - raised;
    std::vector<Marker*> all;
    for (Marker& k : markers) all.push_back(&k);
    for (size_t i = 0; i < people_shown; i++) all.push_back(&people[i]);
    for (size_t i = 0; i < all.size(); i++) {
        Marker& k = *all[i];
        const bool fixed = i < markers.size();
        k.strength = lerp(k.strength, k.faint ? kFaint : 1, std::min(1.0f, seconds / kStoreyFade * 2));
        float x = k.x, y = k.y;
        const float space = kHead * unit + k.reach;
        if (!fixed || ((!k.way() || view->deep || beside) && mx != kLost && std::hypot(x - hx, y - hy) < space)) {
            for (int turn = 0; turn < 6; turn++) {
                if (!view->deep && !k.way()) y = above(x, k.y, k.wide(), k.tall);
                const float far = std::hypot(x - hx, y - hy);
                if (mx != kLost && far < space && !view->deep) {  // in the side view it stays on its floor
                    const float aside = std::sqrt(std::max(0.0f, space * space - (y - hy) * (y - hy)));
                    x = hx + (x < hx ? -aside : aside);
                } else if (mx != kLost && far < space) {
                    x = far < 1 ? hx : hx + (x - hx) * space / far;
                    y = far < 1 ? hy - space : hy + (y - hy) * space / far;
                }
                for (const Marker* o : all) {
                    if (o == &k || turn > 3) continue;
                    const float gap = 0.85f * (k.reach + o->reach), d = std::hypot(x - o->x, y - o->y);
                    if (d >= gap || d < 1) continue;
                    x += (x - o->x) * (gap - d) / d;
                    if (view->deep) y += (y - o->y) * (gap - d) / d;
                }
                x = within(x, k.wide() / 2 + edge, w);
                y = within(y, k.tall / 2 + edge, h);
            }
            // Where there was no room between the others it goes over one of them
            const auto hides = [&](float at_x, float at_y) {
                float most = mx != kLost && std::hypot(at_x - hx, at_y - hy) < 0.7f * space ? 50 : 0;
                for (const Marker* o : all) if (o != &k) most = std::max(most, covered(*o, at_x, at_y, k.wide(), k.tall));
                return most;
            };
            if (float least = hides(x, y); least > 20) {
                const float from_x = x, from_y = y;
                for (const auto& [right, down] : {std::pair{0, -1}, {-1, 0}, {1, 0}, {0, 1}, {-1, -1}, {1, -1}, {0, -2}}) {
                    const float try_x = within(from_x + (float)right * k.tall, k.wide() / 2 + edge, w), try_y = within(from_y + (float)down * k.tall, k.tall / 2 + edge, h);
                    if (down > 0 && !view->deep) continue;
                    if (const float one = hides(try_x, try_y); one < least - 5) least = one, x = try_x, y = try_y;
                }
            }
        }
        if (k.shown_x == kLost) {
            k.shown_x = x, k.shown_y = y;
            continue;
        }
        const float dx = x - k.shown_x, dy = y - k.shown_y, far = std::hypot(dx, dy);
        const float share = far < 0.1f ? 1 : std::min(std::min(1.0f, seconds * 10), 360 * unit * seconds / far);
        k.shown_x += dx * share, k.shown_y += dy * share;
    }
}

std::vector<Sprite> RoomMap::Page::draw(float seconds) {
    std::vector<Sprite> out;
    if (!view || !view->plan.image) return out;
    const RoomPlan& p = view->plan;
    const float u = unit, iw = (float)p.image->w, ih = (float)p.image->h;
    // Until the map of the new view is there, the old one stays as it was.
    const bool current = view->deep == now.deep;
    if (current) {
        const Point at = player();
        const Rect& e = view->extent;
        constexpr float kAround = 6;
        const bool off = view->deep ? !view->ground.near(at.x, at.z) : at.x < e.x - kAround || at.x > e.right() + kAround || at.z > e.bottom() + kAround;
        astray = off == off_map ? 0 : astray + seconds;
        if (astray > kSure) off_map = off;
        const float x = within(p.px(at.x), (kHeadTall / 2 + kInside) * u, iw), y = std::max(60 * u, std::min(ih - 10 * u, p.py(at.z))), k = mx == kLost ? 1 : std::min(1.0f, seconds * 12);
        mz = mx == kLost ? y : lerp(mz, y, k);
        mx = mx == kLost ? x : lerp(mx, x, k);
        mark();
        if (peopled != live) {
            peopled = live;
            meet();
        }
    }
    const float seen_x = mx == kLost ? iw / 2 : mx, seen_y = mx == kLost ? ih / 2 : mz;
    const float fits = whole ? std::min({1.0f, w / iw, h / ih}) : 1, z = zoom = std::fabs(fits - zoom) < 0.002f ? fits : lerp(zoom, fits, std::min(1.0f, seconds * 10)), size = std::max(z, 0.6f);
    const float left = -slide(z * seen_x - w / 2, z * iw - w), top = -slide(z * seen_y - h * 0.55f, z * ih - h);
    if (before) {
        // the player is at the same place in both
        const RoomPlan& b = before->plan;
        const Point at = on_map(before->deep, before->turned, now.place);
        out.push_back({b.image, left + z * (seen_x - b.px(at.x)), top + z * (seen_y - b.py(at.z)), z * (float)b.image->w, z * (float)b.image->h, 1 - fade});
    }
    out.push_back({p.image, left, top, z * iw, z * ih, before ? fade : 1});
    for (size_t i = 0; i < live->shapes.size() && current; i++) {
        const Shape& s = *live->shapes[i];
        if (!live->moves[i] || !s.counts(view->deep) || (!view->deep && (s.box.low[2] > now.place[2] || s.box.high[2] < now.place[2]))) continue;
        const Point a = on_map(view->deep, view->turned, s.box.low), b = on_map(view->deep, view->turned, s.box.high);
        const float x = p.px(std::min(a.x, b.x)), y = p.py(std::min(a.z, b.z)), wide = p.px(std::max(a.x, b.x)) - x, high = std::max(6 * u, p.py(std::max(a.z, b.z)) - y);
        if (wide >= 6 * u) out.push_back({mover, left + z * x, top + z * y, z * wide, z * high});
    }
    place(seconds);
    const auto place_of = [&](const Marker& k) { return Rect{left + z * k.shown_x - size * k.wide() / 2, top + z * k.shown_y - size * k.tall / 2, size * k.wide(), size * k.tall}; };
    std::vector<Rect> taken;  // by signs, by the player, and then by words
    for (const Marker& k : markers) if (!hidden(k)) taken.push_back(place_of(k));
    for (size_t i = 0; i < people_shown; i++) if (!hidden(people[i])) taken.push_back(place_of(people[i]));
    if (mx != kLost && !off_map) taken.push_back({left + z * mx - size * kHeadTall * u / 2, top + z * (mz - raised) - size * (kHeadUp + kHeadTall / 2) * u, size * kHeadTall * u, size * kHeadTall * u});
    const auto show = [&](const Marker& k) {
        if (hidden(k)) return;
        const Rect at = place_of(k);
        out.push_back({k.icon, at.x, at.y, at.w, at.h, k.strength, k.n});
        if (k.text.empty() || k.faint) return;
        const float gap = 2 * u;
        if (k.numbered) {  // all in one row at the foot of the doors: over them is who stands there
            const float high = 0.9f * size * kTextTall * u, wide = wide_of(k.text, high);
            out.push_back({nullptr, at.x + at.w / 2 - wide / 2, at.bottom() + gap, wide, high, k.strength, 1, k.text}), taken.push_back({at.x, at.bottom() + gap, at.w, high});
            return;
        }
        // Where it leads, over the sign or else under it or beside it: where the least is covered
        const std::string words = words_of ? words_of(k.text) : k.text;
        if (words.empty()) return;  // a changed game may have no name
        const float high = kTextTall * u, wide = wide_of(words, high), mid = at.x + at.w / 2 - wide / 2;
        std::vector<Rect> spots;
        for (const float y : {at.y - high - gap, at.bottom() + gap, at.y - 2 * (high + gap), at.bottom() + high + 2 * gap})
            for (const float x : {mid, at.right() - wide, at.x}) spots.push_back({x, y, wide, high});
        for (const float x : {at.x - wide - gap, at.right() + gap}) spots.push_back({x, at.y + (at.h - high) / 2, wide, high});
        float least = kMost;
        Rect best;
        for (const Rect& r : spots) {
            const float in = kInside * u;
            float cost = 500 * u * (std::max(0.0f, in - r.x) + std::max(0.0f, r.right() + in - w) + std::max(0.0f, in - r.y) + std::max(0.0f, r.bottom() + in - h)) + (float)(&r - spots.data());
            for (const Rect& o : taken) cost += 200 * std::max(0.0f, std::min(o.right(), r.right()) - std::max(o.x, r.x)) * std::max(0.0f, std::min(o.bottom(), r.bottom()) - std::max(o.y, r.y)) / std::min(o.w * o.h, wide * high);
            if (cost < least) least = cost, best = r;
        }
        if (least > 30 + (float)spots.size()) return;  // nowhere without covering something
        taken.push_back(best);
        out.push_back({nullptr, best.x, best.y, best.w, best.h, k.strength, 1, words});
    };
    for (const bool numbered : {true, false})
        for (const Marker& k : markers) if (k.numbered == numbered) show(k);
    for (size_t i = 0; i < people_shown; i++) show(people[i]);
    if (const ImagePtr& head = icons[(size_t)art::Sign::Mario + std::min<size_t>(now.character, 3)]; head && !off_map && mx != kLost) {
        const float tall = size * kHeadTall * u, wide = tall * (float)head->w / (float)head->h;
        out.push_back({head, left + z * mx - wide / 2, top + z * (mz - raised) - size * kHeadUp * u - tall / 2, wide, tall});
    }
    const float pad = 15 * u, n = kFadeEdge * u, hidden[4] = {-left - pad, z * iw + left - w - pad, -top - pad, z * ih + top - h - pad};
    for (int i = 0; i < 4; i++)
        if (hidden[i] > 0) out.push_back({edges[(size_t)i], i == 1 ? w - n : 0, i == 3 ? h - n : 0, i < 2 ? n : w, i < 2 ? h : n, std::min(1.0f, hidden[i] / (40 * u))});
    return out;
}

RoomMap::RoomMap(std::function<art::Signs()> signs, std::function<art::Picture(const std::string& name)> figure, Words words) : page_(std::make_unique<Page>()) {
    page_->figure_of = std::move(figure), page_->words_of = std::move(words);
    page_->work.run([page = page_.get(), signs = std::move(signs)]() -> std::function<void()> {
        auto all = std::make_shared<Icons>();
        const art::Signs from = signs();
        for (size_t i = 0; i < from.size(); i++)
            if (ImagePtr one = image_of(from[i])) (*all)[i] = i < art::kFirstHead || i > (size_t)art::Sign::Hint ? rimmed(one, (float)one->h / 22) : one;
        (*all)[0] = rimmed(door(), 5), (*all)[kPipe] = rimmed(pipe(), 5), (*all)[kUp] = rimmed(lift(true, false), 5), (*all)[kDown] = rimmed(lift(false, true), 5), (*all)[kLift] = rimmed(lift(true, true), 5), (*all)[kHole] = rimmed(hole(true), 5), (*all)[kWarp] = rimmed(hole(false), 5);
        return [page, all] { page->icons = std::move(*all), page->marked = nullptr, page->peopled = nullptr; };
    });
}
RoomMap::~RoomMap() = default;

void RoomMap::take() { page_->work.take(); }
ImagePtr RoomMap::sign(art::Sign which) const { return page_->icons[(size_t)which]; }
ImagePtr RoomMap::person(const std::string& figure) { return page_->person(figure); }
uint32_t RoomMap::kinds() const {
    uint32_t all = 0;
    const auto add = [&](const Marker& k) {
        if (kind_of(k)) all |= 1u << kind_of(k);
    };
    for (const Marker& k : page_->markers) add(k);
    for (size_t i = 0; i < page_->people_shown; i++) add(page_->people[i]);
    return all;
}
void RoomMap::finish() { page_->work.finish(); }
int RoomMap::drawn() const { return page_->drawn; }

std::string RoomMap::describe() const {
    const Page& p = *page_;
    if (!has_map(p.room) || !p.view || !p.view->plan.image) return "no map";
    constexpr const char* kNames[kIcons] = {"door", "shop", "people", "places", "things", "save", "mario", "peach", "bowser", "luigi", "hint", "inn", "fortune", "cards", "cook", "bar", "goal", "lock", "peg", "block", "spring", "cloud", "pipe", "up", "down", "lift", "hole", "warp"};
    const View& v = *p.view;
    const Point at = on_map(v.deep, v.turned, p.now.place);
    std::string out = std::string(v.deep ? "3D" : "2D") + " drawn " + std::to_string(p.drawn) + " faces " + std::to_string(v.ground.kinds.size()) + " pale " + std::to_string(std::ranges::count(v.plan.fate, Storeys::Other)) + " storey " + std::to_string(p.storey) + " of " +
                      std::to_string(v.storeys->cuts().size() + 1) + " field " + std::to_string(v.plan.image->w) + 'x' + std::to_string(v.plan.image->h) + " scale " + std::to_string((int)std::lround(v.plan.scale * 10)) + " from " + std::to_string((int)v.extent.x) + ' ' + std::to_string((int)v.extent.y) + " to " + std::to_string((int)v.extent.right()) + ' ' + std::to_string((int)v.extent.bottom()) + " at " + std::to_string((int)std::lround(at.x / 5) * 5) + ' ' + std::to_string((int)std::lround(at.z / 5) * 5) + (p.raised > 1 ? " raised " + std::to_string((int)p.raised) : "") + (p.off_map ? " off" : "") + (v.hides(at.x, at.y, at.z) ? " hidden" : "");
    const auto tell = [&](const Marker& k) {
        out += std::string(" ") + kNames[k.kind];
        for (const auto& [name, picture] : p.figures)
            if (k.kind < art::kSigns && picture == k.icon && picture != p.icons[(size_t)art::Sign::People]) out += ":" + name;
        out += (k.text.empty() ? "" : ">" + k.text) + (k.n > 1 ? "*" + std::to_string(k.n) : "") + (k.faint ? "~" : "");
    };
    for (const Marker& k : p.markers) tell(k);
    for (size_t i = 0; i < p.people_shown; i++) tell(p.people[i]);
    return out;
}

bool RoomMap::none() const { return page_->room[0] && !has_map(page_->room); }

std::vector<Sprite> RoomMap::show(const char* room, const State& s, const std::shared_ptr<const Live>& live, const Tones& tones, float w, float h, float unit, float seconds, bool whole, uint32_t signs, int spoilers) {
    Page& p = *page_;
    p.whole = whole, p.signs = signs, p.spoilers = spoilers;
    p.work.take();
    if (strcmp(room, p.room) != 0 || w != p.w || h != p.h || unit != p.unit) p.w = w, p.h = h, p.unit = unit, p.enter(room);
    if (!has_map(p.room)) return {};
    p.tones = tones;
    if (const uint32_t tone = mix(tones[0], tones[1], 0.8f); !p.mover || tone != p.mover_tone) p.mover = plain(tone), p.mover_tone = tone;
    if (live && s.in_room() && !strcmp(s.room, p.room) && !strcmp(live->room, p.room)) {
        const bool turned = s.deep ? p.now.turned : s.turned;  // seen from above it stays as it was from the side
        p.now = s, p.now.turned = turned, p.live = live;
    }
    p.look(seconds);
    return p.draw(seconds);
}

}  // namespace hud
