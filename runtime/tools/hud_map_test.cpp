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

constexpr uint32_t kBase = guestmap::kTextBase + 0x600000, kWork = kBase, kGroup = kWork + 0x34C, kList = kBase + 0x1000, kNames = kBase + 0x4000, kCorners = kBase + 0x5000, kPeople = kBase + 0x9000;
constexpr uint32_t kEachShape = 0x114;

void real(uint32_t at, float v) { st32(at, std::bit_cast<uint32_t>(v)); }

// A box that is drawn out in depth, open in front and behind, as the game's are
struct Memory {
    Addresses at{};
    int shapes = 0;
    Memory() {
        memset(ppc_ptr(kBase), 0, 0x10000);
        at.shapes = kBase + 0xF000, at.people = kBase + 0xF004, at.objects = kBase + 0xF008, at.items = kBase + 0xF00C;
        st32(at.shapes, kWork), st32(kWork + 0x698, 1), st32(kGroup, 1), st32(kGroup + 0x18C, kList);
        st32(at.people, kPeople), st32(kPeople + 4, 1), st32(kPeople + 8, kPeople + 0x100);
        st32(kPeople + 0x100 + 8, 1), strcpy((char*)ppc_ptr(kPeople + 0x100 + 0x24), "man1"), real(kPeople + 0x100 + 0x2A0, 40);
    }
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
    check(l->people.size() == 1 && l->people[0].name == "man1" && l->people[0].place[0] == 40 && !l->people[0].hidden && l->objects.empty(), "who is there");
    const uint32_t look = l->look;
    check(looks(5)->look == look, "nothing new");
    st16(m.shape(part), 1);
    l = looks(1);
    check(l->look != look && !l->shapes[2]->on && !l->moves[2], "one that is switched off is another at once");
    const uint32_t then = l->look;
    for (int i = 0; i < 8; i++) m.corners(0, -500, 500 + (float)i, -100, 0, -100, 100), l = looks(1);
    check(l->look == then + 1 && l->moves[0], "one that moves leaves the map once");
    l = looks(30);
    check(l->look == then + 2 && !l->moves[0] && l->shapes[0]->box.high[0] == 507, "and comes back when it stands");
    st32(m.shape(0) + 0xDC, 0x12345678), st32(m.shape(1) + 8, 3);
    check(looks(1)->shapes[0]->triangles.empty() && looks(1)->shapes.size() == 3, "pointers that lead nowhere");
    st32(kGroup + 0x188, 0xFFFFFFFF), st32(kPeople + 4, 0x7FFFFFFF);
    check(looks(1) != nullptr, "numbers that are far too large");
    State away = s;
    away.sequence = kChange;
    check(!reader.read(m.at, away), "between two rooms there is none");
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
    State s = in_room();
    m.add("jimen", 0, -500, 500, -100, 0, -100, 100);
    LiveReader reader;
    auto l = reader.read(m.at, s);
    RoomMap map([](Rooms&) { return true; }, [] {
        art::Signs signs;
        for (art::Picture& p : signs) p.w = p.h = 8, p.pixels.assign(64, 0xFF0000FF);
        return signs;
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
    shows("he1_01", 60);
    check(all.size() == 2 && all[0].alpha == 1, "until it is there");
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

}  // namespace

void hud_map_tests() {
    live();
    ground();
    map();
}
