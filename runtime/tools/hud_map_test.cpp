// SPDX-License-Identifier: MPL-2.0
// The room around the player in the game's memory, and its map.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "guest_map.h"
#include "hud/live.h"
#include "hud/map.h"
#include "hud/side_view.h"
#include "runtime.h"
#include "system_test.h"

namespace {

using namespace hud;

constexpr uint32_t kBase = guestmap::kTextBase + 0x600000, kWork = kBase, kGroup = kWork + 0x34C, kList = kBase + 0x1000, kNames = kBase + 0x4000, kCorners = kBase + 0x5000, kPeople = kBase + 0x9000, kObjects = kBase + 0xA000, kRows = kBase + 0xB000;
constexpr uint32_t kEachShape = 0x114;

void real(uint32_t at, float v) { st32(at, std::bit_cast<uint32_t>(v)); }

// A box that is drawn out in depth, open in front and behind, as the game's are
struct Memory {
    Addresses at{};
    int shapes = 0;
    Memory() {
        memset(ppc_ptr(kBase), 0, 0x10000);
        at.shapes = kBase + 0xF000, at.people = kBase + 0xF004, at.objects = kBase + 0xF008, at.items = kBase + 0xF00C, at.doors = kBase + 0xF010, at.shops = kBase + 0xF014, at.lifts = kBase + 0xF018;
        at.chest = 0x80006100, at.save = 0x80006104, at.places[8] = 0x80006108;
        st32(at.shapes, kWork), st32(kWork + 0x698, 1), st32(kGroup, 1), st32(kGroup + 0x18C, kList);
        st32(at.people, kPeople), st32(kPeople + 4, 1), st32(kPeople + 8, kPeople + 0x100);
        st32(kPeople + 0x100 + 8, 1), st32(kPeople + 0x100 + 0x298, 5), strcpy((char*)ppc_ptr(kPeople + 0x100 + 0x24), "man1"), real(kPeople + 0x100 + 0x2A0, 40);
    }
    uint32_t word(const char* s) {  // where a text is
        const uint32_t a = texts;
        return strcpy((char*)ppc_ptr(a), s), texts += 32, a;
    }
    uint32_t texts = kRows + 0x1000;
    uint32_t shape(int i) const { return kList + (uint32_t)i * kEachShape; }
    void corners(int i, float x0, float x1, float low, float high, float z0, float z1) {
        const float sides[4][4] = {{x0, high, x1, high}, {x1, high, x1, low}, {x1, low, x0, low}, {x0, low, x0, high}};
        for (int k = 0; k < 8; k++) {
            const float* s = sides[k / 2];
            const float a[3] = {s[0], s[1], z0}, b[3] = {s[2], s[3], z0}, c[3] = {s[0], s[1], z1}, d[3] = {s[2], s[3], z1};
            const float* const t[2][3] = {{a, c, b}, {b, c, d}};
            for (int n = 0; n < 9; n++) real(kCorners + (uint32_t)(i * 8 + k) * 84 + 4 * (uint32_t)n, t[k & 1][n / 3][n % 3]);
        }
    }
    int add(const char* name, uint32_t attributes, float x0, float x1, float low, float high, float z0, float z1, int parent = -1) {
        const int i = shapes++;
        const uint32_t e = shape(i), text = kNames + 64 * (uint32_t)i;
        strcpy((char*)ppc_ptr(text), name), st32(text + 32, text);
        st32(e + 4, attributes), st32(e + 8, text + 32), st16(e + 0xD8, 8), st32(e + 0xDC, kCorners + (uint32_t)i * 8 * 84);
        if (parent >= 0) st32(e + 0x104, shape(parent));
        corners(i, x0, x1, low, high, z0, z1);
        st32(kGroup + 0x188, (uint32_t)shapes);
        return i;
    }
};

float area(const Ground& g, AreaKind kind, const std::vector<uint8_t>* fate = nullptr, uint8_t whose = 0) {
    float sum = 0;
    for (size_t i = 0; i < g.kinds.size(); i++) {
        const float* f = &g.floor[9 * i];
        if (g.kinds[i] == kind && (!fate || (*fate)[i] == whose)) sum += std::fabs((f[3] - f[0]) * (f[8] - f[2]) - (f[5] - f[2]) * (f[6] - f[0])) / 2;
    }
    return sum;
}
bool about(float a, float b) { return std::fabs(a - b) < 0.05f * std::max(1.0f, b); }

State in_room() {
    State s{};
    s.steps = 1, s.sequence = kGame, s.stage = 2;
    strcpy(s.room, "he1_01");
    return s;
}

void live() {
    Memory m;
    const State s = in_room();
    m.add("jimen", 0, -500, 500, -100, 0, -100, 100);
    const int door = m.add("A2D_doa", Shape::OnlyFlat, 100, 130, 0, 50, -10, 10), part = m.add("doa_part", Shape::OnlyFlat, 130, 160, 0, 60, -10, 10, door);
    LiveReader reader;
    const auto looks = [&](int times) { std::shared_ptr<const Live> l; for (int i = 0; i < 6 * times; i++) l = reader.read(m.at, s); return l; };
    auto l = looks(1);
    check(l && l->shapes.size() == 3 && l->shapes[0]->name == "jimen" && l->shapes[0]->triangles.size() == 8 && l->shapes[0]->counts(true) && !l->shapes[1]->counts(true) && l->shapes[1]->counts(false), "the shapes of a room, in 3D and in 2D");
    const Box b = l->box("A2D_doa");
    check(b.there() && b.low[0] == 100 && b.high[0] == 160 && b.high[1] == 60 && !l->box("nothing").there() && !l->box("").there(), "a door with all its parts");
    check(l->things.size() == 1 && l->things[0].kind == Live::Thing::Person && l->things[0].place[0] == 40 && l->ways.empty(), "who is there");
    const uint64_t look = l->look;
    check(looks(5)->look == look, "nothing new");
    st16(m.shape(part), 1);
    l = looks(1);
    check(l->look != look && !l->shapes[2]->on && !l->moves[2], "one that is switched off is another at once");
    const uint64_t then = l->look;
    const auto move = [&](float far) { m.corners(0, -500, 500 + far, -100, 0, -100, 100), real(m.shape(0) + 0xC, far), l = looks(1); };
    move(1);
    const uint64_t without = l->look;
    for (int i = 2; i < 8; i++) move((float)i);
    check(without != then && l->look == without && l->moves[0], "one that moves leaves the map once");
    l = looks(30);
    check(l->look != without && l->look != then && !l->moves[0] && l->shapes[0]->box.high[0] == 507, "and comes back when it stands");
    move(0), l = looks(30);
    check(l->look == then, "where it was before, it is the same map");
    m.corners(0, -500, 600, -100, 0, -100, 100), real(m.shape(0) + 0xC, 9), reader.forget();
    l = reader.read(m.at, s);
    check(!l->moves[0] && l->shapes[0]->box.high[0] == 600, "after a state was loaded all is as if it always stood there, at once");
    move(0);
    reader.forget();
    looks(1);
    st32(m.shape(0) + 0xDC, 0x12345678), st32(m.shape(1) + 8, 3);
    check(looks(1)->shapes[0]->triangles.empty() && looks(1)->shapes.size() == 3, "pointers that lead nowhere");
    st32(kGroup + 0x188, 0xFFFFFFFF), st32(kPeople + 4, 0x7FFFFFFF);
    check(looks(1) != nullptr, "numbers that are far too large");
    State away = s;
    away.sequence = kChange;
    check(!reader.read(m.at, away), "between two rooms there is none");
}

void ways_and_things() {
    Memory m;
    const uint32_t doors = kRows, lifts = kRows + 0x600, shops = kRows + 0x620, door = kRows + 0x680, pipe = door + 0x40, lift = pipe + 0x40, shop = lift + 0x40, items = kRows + 0x800;
    st32(m.at.doors, doors), st32(m.at.lifts, lifts), st32(m.at.shops, shops);
    st32(doors + 0x36C, door), st32(doors + 0x370, 2), st32(doors + 0x474, 2), st32(door + 0x2C, m.word("A2_doa")), st32(door + 0x30, m.word("A3_doa"));
    st32(doors + 0x2DC, pipe), st32(doors + 0x2E0, 1), st32(doors + 0x364, 1), st32(pipe + 0x10, m.word("A2_dokan")), st32(pipe + 0x14, 0x12345678);
    st32(lifts + 4, 1), st32(lifts + 8, lift), st32(lift + 0x14, m.word("A2_ere")), st32(lift + 0x18, m.word("A2_ere"));
    st32(shops, shop), st32(shops + 4, 2), st32(shop, 1), st32(shop + 4, m.word("yado")), st32(shop + 20, 16), st32(shop + 24, m.word("")), st32(shop + 32, m.word("A2D_counter"));
    m.add("A2D_counter", 0, 300, 320, 0, 30, -10, 10);
    st32(door + 0x24, m.word("doa2")), st32(door + 0x34, m.word("he1_02")), st32(door + 0x38, m.word("doa1"));
    st32(kPeople + 4, 3);
    const uint32_t keeper = kPeople + 0x100 + 0x748, enemy = keeper + 0x748;
    st32(keeper + 8, 0x40000001), st32(keeper + 0x298, 5), st32(enemy + 0x298, 5), strcpy((char*)ppc_ptr(keeper + 0x24), "yado"), st32(enemy + 8, 1), st32(enemy + 0x49C, 125), strcpy((char*)ppc_ptr(enemy + 0x24), "npc_00000001");
    st32(m.at.objects, kObjects), st32(kObjects, 5), st32(kObjects + 4, kObjects + 0x10);
    const uint32_t runs[5] = {0x80006100, 0x80006104, 0x80006108, 0x8000610C, 0x80006100};
    for (uint32_t i = 0; i < 5; i++) st32(kObjects + 0x10 + i * 0x2A8, i < 4 ? 1 : 0x4001), st32(kObjects + 0x10 + i * 0x2A8 + 0x240, runs[i]), st32(kObjects + 0x10 + i * 0x2A8 + 0x254, (uint32_t)(-130000000 + 527));
    st32(m.at.items, items), st32(items, 3), st32(items + 4, items + 0x10);
    for (uint32_t i = 0; i < 3; i++) st32(items + 0x10 + i * 0x88, i == 1 ? 3 : 1), st32(items + 0x10 + i * 0x88 + 0x2C, i == 2 ? 0u : (uint32_t)(-130000000 + 611));
    const auto l = LiveReader().read(m.at, in_room());
    check(l->ways.size() == 3 && l->ways[0].kind == Live::Way::Door && l->ways[0].shape[0] == "A2_doa" && l->ways[0].shape[1] == "A3_doa" && l->ways[1].kind == Live::Way::Pipe && l->ways[1].shape[0] == "A2_dokan" && l->ways[1].shape[1].empty() && l->ways[2].shape[1] == "A2_ere", "the ways that are open");
    check(l->ways[0].name == "doa2" && l->ways[0].room == "he1_02" && l->ways[0].to == "doa1", "where one of them leads");
    std::string all;
    for (const Live::Thing& t : l->things) all += std::to_string(t.kind) + ":" + std::to_string(t.flag) + " ";
    check(l->things[0].sort == 16 && l->things[0].place[0] == 310 && l->things[2].sort == 1 && l->things[2].name == "yado" && l->things[5].sort == 8, "what each serves and which place it is");
    check(all == "1:-1 0:-1 1:-1 2:527 3:-1 4:-1 5:611 ", "a tiny shop, a person, a shopkeeper, a chest, a save block, a place and an item: " + all);
}

void ground() {
    Memory m;
    const State s = in_room();
    m.add("jimen", 0, -500, 500, -100, 0, -100, 100);
    m.add("behind", 0, 0, 200, 50, 100, -400, -300);
    m.add("mizu", 0x100, 300, 400, -20, 10, -100, 100);
    m.add("hasigo", 0x400, 0, 4, 0, 100, -100, 100);
    m.add("naraku", 0x2000, -900, 900, -900, -800, -100, 100);
    m.add("a3", Shape::OnlyDeep, -300, -200, 0, 40, -50, 50);
    m.add("block", Shape::Object, -100, -80, 50, 70, -50, 50);
    const auto l = LiveReader().read(m.at, s);
    std::vector<uint8_t> fate;
    const Ground side = side_view(*l, 0, fate);
    check(fate.size() == side.kinds.size() && about(area(side, Floor, &fate, Storeys::Own), 100 * 10), "2D: a cut at the player's depth");
    std::vector<uint8_t> last;
    const Ground at_end = side_view(*l, -100, last);
    check(about(area(at_end, Floor, &last, Storeys::Own), 100 * 10), "also at the end of its depth");
    check(about(area(side, Floor, &fate, Storeys::Other), 20 * 5), "what lies deeper is another part");
    check(about(area(side, Water), 10 * 3) && about(area(side, Ladder), 1.6f * 10), "water and a ladder");
    const Rect e = extent(side);
    check(e.x == -50 && e.right() == 50 && std::fabs(e.y + 10) < 0.01f && std::fabs(e.bottom() - 10) < 0.01f, "as large as the ground, without the abyss");
    const Ground above = ground_from_above(*l);
    check(about(area(above, Floor), 100 * 20 + 20 * 10 + 10 * 10) && std::ranges::count(above.kinds, Obstacle) > 0, "3D: the ground from above");
    check(depth_key(*l, 0) == depth_key(*l, 20) && depth_key(*l, 0) != depth_key(*l, -350), "another depth");

    // A bridge over the ground: another storey
    Memory two;
    two.add("jimen", 0, -500, 500, -10, 0, -500, 500), two.add("hasi", 0, -300, 300, 190, 200, -300, 300);
    const Ground both = ground_from_above(*LiveReader().read(two.at, s));
    const Storeys storeys(both);
    check(storeys.cuts().size() == 1 && storeys.storey(0, 0, 0, 0, 0) == 0 && storeys.storey(0, 20, 0, 0, 0) == 1, "a bridge is a storey of its own");
    const Tones tones{0x4A7AD6, 0xBED4FA, 0x1E3C8C};
    const RoomPlan low = room_plan(both, extent(both), storeys, 0, nullptr, tones, 600, 400, 1), high = room_plan(both, extent(both), storeys, 1, nullptr, tones, 600, 400, 1);
    check(storeys.hides(low, 0, 20, 0) && !storeys.hides(high, 0, 20, 0) && !storeys.hides(low, 40, 0, 40), "and pale from below");
    const auto pixel = [](const RoomPlan& p, float x, float z) { return &p.image->pixels[((size_t)p.py(z) * (size_t)p.image->w + (size_t)p.px(x)) * 4]; };
    check(pixel(low, 40, 40)[3] == 255 && memcmp(pixel(low, 0, 0), pixel(high, 0, 0), 4) != 0 && low.image->pixels[3] == 0, "drawn");
    check(room_plan({}, {}, Storeys(), 0, nullptr, tones, 600, 400, 1).image->w == 600, "nothing at all");
}

void map() {
    Memory m;
    st32(kPeople + 4, 0);
    State s = in_room();
    m.add("jimen", 0, -500, 500, -100, 0, -100, 100);
    LiveReader reader;
    auto l = reader.read(m.at, s);
    std::vector<std::string> asked;
    RoomMap map([] {
        art::Signs signs;
        for (art::Picture& p : signs) p.w = p.h = 8, p.pixels.assign(64, 0xFF0000FF);
        return signs;
    }, [&](const std::string& name) {
        asked.push_back(name);
        art::Picture p;
        if (name == "n_machi_dearle") p.w = p.h = 8, p.pixels.assign(64, 0xFF00FF00);
        return p;
    });
    const Tones tones{0x4A7AD6, 0xBED4FA, 0x1E3C8C};
    std::vector<Sprite> all;
    const auto shows = [&](const char* room, int times = 1) {
        for (int i = 0; i < times; i++) map.finish(), all = map.show(room, s, l, tones, 1192, 768, 1, 1 / 60.0f);
        return !all.empty();
    };
    check(!shows("", 5) && !shows("mac_22", 5) && !shows("he1_02", 5), "no map without a room, in one that has none, or of another than the player's");
    check(shows("he1_01", 5) && all.size() == 2, "the ground and the player " + map.describe());
    const auto head = [&] { return std::pair(all.back().x + all.back().w / 2, all.back().y + all.back().h); };
    const auto [x, y] = head();
    check(std::fabs(x - 1192 / 2.0f) < 2 && all[0].h == 768, "in the middle, where the player is");
    s.place[0] = 200;
    shows("he1_01", 60);
    check(head().first > x + 100, "and goes with the player");
    s.place[1] = 60;
    shows("he1_01", 60);
    check(head().second < y - 30, "up, too");
    s.deep = true;
    shows("he1_01", 3);
    check(all.size() == 3 && all[0].alpha > 0.5f && map.describe().starts_with("3D"), "one view fades into the other " + map.describe());
    {
        RoomMap other([] { return art::Signs{}; }, [](const std::string&) { return art::Picture{}; });
        State there = s;
        const auto show = [&](bool deep, float h) { there.deep = deep, other.show("he1_01", there, l, tones, 1192, h, 1, 1 / 60.0f); };
        show(false, 300), show(true, 300), show(true, 600);  // the first drawing is not awaited
        for (int i = 0; i < 90; i++) other.finish(), show(false, 600);
        check(other.describe().find("1192x600") != std::string::npos, "a drawing for the size before is not taken " + other.describe());
    }
    shows("he1_01", 60);
    check(all.size() == 2 && all[0].alpha == 1, "until it is there");
    const int drawn = map.drawn();
    for (int i = 0; i < 4; i++) s.deep = !s.deep, shows("he1_01", 60);
    check(map.drawn() == drawn && drawn == 2 && all[0].alpha == 1 && map.describe().starts_with("3D"), "turning again and again draws nothing anew: " + std::to_string(map.drawn()));
    m.add("hasi", 0, 0, 100, 20, 40, -100, 100);
    for (int i = 0; i < 6; i++) l = reader.read(m.at, s);
    shows("he1_01", 60);
    check(map.drawn() == drawn + 1, "something new in the room is drawn, in the view that is seen");
    s.deep = false, shows("he1_01", 60), s.deep = true, shows("he1_01", 60);
    check(map.drawn() == drawn + 2, "and in the other when it is");
    st32(kPeople + 4, 0);
    for (int i = 0; i < 6; i++) l = reader.read(m.at, s);
    s.place[0] = 5000;
    shows("he1_01", 60);
    check(all.size() == 2, "for a moment outside");
    shows("he1_01", 120);
    check(all.size() == 1, "nobody stands where there is no ground");
    const std::string was = map.describe();
    s = {};
    l = nullptr;
    check(shows("he1_01", 5) && map.describe() == was, "it stays as it was while the game is left");
    check(!shows("mac_22"), "another room");
}

// What stands on the map of a room of the town for what the game has in it
void signs() {
    std::vector<std::string> asked;
    RoomMap map([] {
        art::Signs signs;
        for (art::Picture& p : signs) p.w = p.h = 8, p.pixels.assign(64, 0xFF0000FF);
        return signs;
    }, [&](const std::string& name) {
        asked.push_back(name);
        art::Picture p;
        if (name.starts_with("n_")) p.w = p.h = 8, p.pixels.assign(64, 0xFF00FF00);
        return p;
    });
    State s = in_room();
    strcpy(s.room, "mac_02"), s.story = 20, s.place[2] = -250;
    auto l = std::make_shared<Live>();
    strcpy(l->room, "mac_02"), l->look = 1;
    const auto shape = [&](const char* name, float x, float y, bool on = true) {
        auto one = std::make_shared<Shape>();
        one->name = name, one->on = on;
        const float corner[4][2] = {{x, y}, {x + 60, y}, {x + 60, y - 50}, {x, y - 50}};
        for (int i = 0; i < 4; i++) {
            const float *p = corner[i], *q = corner[(i + 1) % 4];
            one->triangles.push_back({{{p[0], p[1], -300}, {p[0], p[1], -200}, {q[0], q[1], -300}}}), one->triangles.push_back({{{q[0], q[1], -300}, {p[0], p[1], -200}, {q[0], q[1], -200}}});
        }
        for (const Triangle& t : one->triangles) for (const auto& c : t.at) one->box.add(c);
        l->shapes.push_back(one), l->moves.push_back(false), l->parents.push_back(-1);
    };
    for (int i = 0; i < 36; i++) shape("ground", -1100 + 60 * (float)i, 0);
    std::string seen;
    std::vector<Sprite> all;
    const auto show = [&](uint32_t kinds = ~0u) {
        l = std::make_shared<Live>(*l);
        for (int i = 0; i < 9; i++) all = map.show(s.room, s, l, {0x4A7AD6, 0xBED4FA, 0x1E3C8C}, 1192, 768, 1, 1 / 60.0f, false, kinds), map.finish();
        return seen = map.describe() + " ";
    };
    const auto has = [&](const char* what) { return seen.find(std::string(" ") + what + " ") != seen.npos; };
    const auto person = [&](Live::Thing::Kind kind, float x, const char* name, const char* figure, int sort = 0) { l->things.push_back({kind, {x, 0, -300}, -1, name, figure, sort}); };
    person(Live::Thing::Person, 0, "woman", "n_machi_woman01a"), person(Live::Thing::Person, 60, "man", "n_machi_man02a");
    show();
    check(!has("people") && seen.find("people") == seen.npos && asked.empty() && !(map.kinds() >> (int)art::Sign::People & 1), "nobody opens the map for a townsman " + seen);
    person(Live::Thing::Person, 20, "dearu", "n_machi_dearle");
    show();
    check(has("people:n_machi_dearle") && asked == std::vector<std::string>{"n_machi_dearle"}, "Merlon among them is the one who is shown, as he looks " + seen);
    s.story = 177, show();
    check(!has("people:n_machi_dearle"), "not while the story has sent him away");
    s.story = 20;
    person(Live::Thing::Keeper, 350, "yado", "n_machi_madam01a", 1), person(Live::Thing::Keeper, -860, "mise", "n_machi_shop", 5), person(Live::Thing::Keeper, 900, "mistail", "n_stg2_mist", 2), person(Live::Thing::Keeper, 600, "roten", "n_machi_roten", 13);
    show();
    check(has("inn") && has("shop") && has("fortune") && has("shop:n_machi_roten"), "an inn is no shop, and who has no board stands there himself " + seen);
    l->ways.push_back({Live::Way::Lift, {"up", "up"}, "elv2", "mac_01", "elv1"}), l->ways.push_back({Live::Way::Lift, {"down", "down"}, "elv1", "mac_09", "elv1"}), l->ways.push_back({Live::Way::Door, {"red", "red"}, "doa6_l", "he1_01", "doa1_l"});
    l->ways.push_back({Live::Way::Pipe, {"back", "back"}, "dokan_3", "mac_02", "dokan_3"});
    shape("up", 700, 0), shape("down", -700, 0), shape("red", -400, 1500), shape("back", 0, 1500), shape("A2_tou_doa", -100, 0), shape("A2_sui_03", -700, 1500), l->look++;
    show();
    check(has("up>place_town_03") && has("down>place_town_01") && has("door>1"), "a lift says whether it goes up or down, and where to " + seen);
    check(has("up>place_town_tw") && has("down>place_town_02"), "the lift of the tower, which only a script knows " + seen);
    check(!has("pipe"), "a pipe that only lets one out is no way");
    check(std::ranges::any_of(all, [](const Sprite& p) { return p.text == "place_town_tw"; }), "its name is beside it");
    const auto pictures = [&] { return std::ranges::count_if(all, [](const Sprite& p) { return p.text.empty(); }); };
    const auto before = pictures();
    show(~(1u << (int)art::Sign::Shop));
    check(before - pictures() == 4, "the button for shops takes all services along");

    shape("A2_mon", 400, 0), l->look++;
    show();
    check(!has("door>place_town_02_out"), "a locked gate is no way yet");
    s.story = 65, show();
    check(has("door>place_town_02_out"), "the gate says where it leads to " + seen);

    // The top of the tower: seven doors side by side, and who stands there
    l->ways.clear(), l->things.clear(), s.story = 360, s.place[1] = 1500;
    constexpr const char* kTo[] = {"he1_01", "mi1_01", "ta1_01", "sp1_01", "gn1_01", "wa1_01", "an1_01"};
    for (int i = 0; i < 7; i++) {
        const std::string name = "red" + std::to_string(i);
        shape(name.c_str(), -330 + 100 * (float)i, 1500), l->ways.push_back({Live::Way::Door, {name, name}, "doa" + std::to_string(i), kTo[i], "doa1_l"});
    }
    for (int i = 0; i < 12; i++) shape("roof", -500 + 60 * (float)i, 1490);
    l->look++;
    for (float x = -400; x <= 400; x += 50) {
        s.place[0] = x, l->things.clear(), l->things.push_back({Live::Thing::Person, {x + 40, 1500, -250}, -1, "dearu", "n_machi_dearle"});
        for (int i = 0; i < 6; i++) show();
        std::vector<Sprite> doors, numbers, rest;
        for (size_t i = 1; i < all.size(); i++) (all[i].text.size() == 1 ? numbers : !all[i].text.empty() || !all[i].image || all[i].image->w < 20 && all[i].w != all[i].h ? rest : all[i].image->w > 20 && all[i].h < 40 ? doors : rest).push_back(all[i]);
        const auto over = [](const Sprite& a, const Sprite& b) { return std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x) > 1 && std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y) > 1; };
        check(doors.size() == 7 && numbers.size() == 7, "seven doors with their numbers " + std::to_string(doors.size()) + " " + std::to_string(numbers.size()) + " " + seen);
        if (doors.size() != 7 || numbers.size() != 7) break;
        for (const Sprite& n : numbers) {
            check(n.y == numbers[0].y && n.y > doors[0].y + doors[0].h, "all numbers in one row at the foot of the doors");
            check(std::ranges::count_if(doors, [&](const Sprite& d) { return std::fabs(d.x + d.w / 2 - n.x - n.w / 2) < 1; }) == 1, "each at its own door");
        }
        for (const Sprite& o : rest)
            if (o.w < 300 && o.h < 300)
                for (const auto& row : {doors, numbers}) for (const Sprite& d : row) check(!over(o, d), "nobody and nothing covers a door or its number, with the player at " + std::to_string((int)x));
    }
}

}  // namespace

void hud_map_tests() {
    live();
    ways_and_things();
    ground();
    map();
    signs();
}
