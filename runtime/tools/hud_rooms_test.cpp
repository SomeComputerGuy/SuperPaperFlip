// SPDX-License-Identifier: MPL-2.0
// The rooms of a disc: a small program with scripts, made here.
#include <bit>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "guest_map.h"
#include "hud/rooms.h"
#include "system_test.h"

namespace {

using namespace hud;

struct Writer {  // of big-endian words, with pointers to what comes later
    uint32_t base;
    std::vector<uint8_t> bytes;
    uint32_t at() const { return base + (uint32_t)bytes.size(); }
    uint32_t word(uint32_t v) {
        const uint32_t a = at();
        for (int i = 3; i >= 0; i--) bytes.push_back((uint8_t)(v >> 8 * i));
        return a;
    }
    void half(uint32_t v) { bytes.push_back((uint8_t)(v >> 8)), bytes.push_back((uint8_t)v); }
    void number(float v) { word(std::bit_cast<uint32_t>(v)); }
    void put(uint32_t a, uint32_t v) { for (int i = 0; i < 4; i++) bytes[a - base + i] = (uint8_t)(v >> (24 - 8 * i)); }
    uint32_t text(const std::string& s) {
        const uint32_t a = at();
        bytes.insert(bytes.end(), s.begin(), s.end()), bytes.push_back(0);
        while (bytes.size() & 3) bytes.push_back(0);
        return a;
    }
};

constexpr int32_t kStory = -170000000, kDone = -130000000, kLocal = -30000000;  // GSW(0), GSWF(0), LW(0)
constexpr uint32_t kCode = 0x80100000, kStranger = kCode + 0x7000, kAsks = kCode + 0x7100;
const char* const kFunctions[] = {"mapDataPtr", "evtSetValue", "evtSetFloat", "evt_door_set_map_door_descs", "evt_door_set_dokan_descs", "evt_machi_set_elv_descs", "evt_door_set_door_descs", "tippiHidden", "evt_door_enable_disable_map_door_desc",
                                  "evt_door_enable_disable_dokan_desc", "evt_seq_mapchange", "evt_mobj_blk", "evt_mobj_thako", "evt_mobj_zyo", "evt_mobj_save_blk", "evt_mobj_eria_block", "evt_mobj_sui", "evt_mobj_hip_kui", "evt_mobj_hunmer_blk",
                                  "evt_mobj_jumpstand", "evt_mobj_jump_kumo", "evt_item_entry", "evt_npc_entry", "evt_npc_set_position", "evt_npc_entry_from_template", "evt_shop_set_defs", "evt_sub_get_mapname"};

struct Game {
    console::Map map;
    Writer data{guestmap::kModuleBase + 0x10000, {}};
    std::map<std::string, uint32_t> texts;
    Game() { for (const char* f : kFunctions) map.insert({f, kCode + 0x100 * (uint32_t)map.size()}); }
    uint32_t text(const std::string& s) {
        const auto [i, fresh] = texts.try_emplace(s, 0);
        return fresh ? i->second = data.text(s) : i->second;
    }
    struct Script {
        Game& g;
        std::vector<uint32_t> words;
        Script& op(uint32_t op, std::vector<int64_t> with = {}) {
            words.push_back((uint32_t)with.size() << 16 | op);
            for (int64_t v : with) words.push_back((uint32_t)v);
            return *this;
        }
        Script& call(const char* f, std::vector<int64_t> with = {}) { return with.insert(with.begin(), g.map.at(f)), op(92, with); }
        Script& call(uint32_t f, std::vector<int64_t> with = {}) { return with.insert(with.begin(), f), op(92, with); }
        uint32_t end() {
            op(2), op(1);
            const uint32_t a = g.data.at();
            for (uint32_t w : words) g.data.word(w);
            return a;
        }
    };
    Script script() { return {*this, {}}; }

    recomp::Program program(const std::map<std::string, uint32_t>& rooms) {
        Writer code{kCode, std::vector<uint8_t>(0x8000)}, list{0x80200000, {}};
        std::vector<uint32_t> entries;
        for (const auto& [name, script] : rooms) entries.push_back(list.word(text(name))), list.word(text("file_" + name)), list.word(0);
        const uint32_t table = list.at();
        for (uint32_t e : entries) list.word(e);
        list.word(0);
        const auto load = [](uint32_t at_register, uint32_t v, uint32_t (&w)[2]) { w[0] = 0x3C000000 | at_register << 21 | (v + 0x8000) >> 16, w[1] = 0x38000000 | at_register << 21 | at_register << 16 | (v & 0xFFFF); };
        uint32_t w[2], a = map.at("mapDataPtr");
        load(4, table, w), code.put(a, w[0]), code.put(a + 4, w[1]);
        a = kCode + 0x6000;
        for (const auto& [name, script] : rooms) {
            load(3, text(name), w), code.put(a, w[0]), code.put(a + 4, w[1]);
            code.put(a + 8, 0x48000001 | ((map.at("mapDataPtr") - (a + 8)) & 0x3FFFFFC));
            load(5, script, w), code.put(a + 12, w[0]), code.put(a + 16, w[1]), code.put(a + 20, 0x90A30018), a += 24;
        }
        for (uint32_t f : {kStranger, kAsks}) code.put(f, 0x60000000), code.put(f + 8, 0x4E800020);
        code.put(kAsks + 4, 0x48000001 | ((map.at("evtSetValue") - (kAsks + 4)) & 0x3FFFFFC)), code.put(kStranger + 4, 0x60000000);
        recomp::Program p;
        p.add({kCode, true, code.bytes}), p.add({list.base, false, list.bytes}), p.add({data.base, false, data.bytes});
        return p;
    }
};

const Thing* find(const Room& r, const std::string& name) {
    for (const Thing& t : r.things) if (t.name == name) return &t;
    return nullptr;
}
bool during(const When& w, int from, int to) {
    for (int i = 0; i < (int)kStorySteps; i++) if (w.story[(size_t)i] != (i >= from && i <= to)) return false;
    return true;
}
constexpr int kEnd = (int)kStorySteps;

void scripts() {
    Game g;
    const auto name = [&](const char* s) { return (int64_t)g.text(s); };
    const auto save = [&](Game::Script& s, const char* n, int64_t x = 0) -> Game::Script& { return s.call("evt_mobj_save_blk", {name(n), x, 2, 3}); };
    const uint32_t doors = g.data.at();
    for (uint32_t v : {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u}) g.data.word(v);
    const uint32_t pipes = g.data.at();
    for (uint32_t v : {1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u}) g.data.word(v);
    const auto fill = [&](uint32_t at, const char* s) { const uint32_t t = g.text(s); g.data.put(at, t); };
    fill(doors + 4, "doa1_l"), fill(doors + 8, "doa1_r"), fill(doors + 0xC, "A2D_doa1"), fill(doors + 0x10, "A3D_doa1"), fill(doors + 0x14, "he1_02"), fill(doors + 0x18, "doa2_l");
    fill(pipes + 8, "dokan_1"), fill(pipes + 0x10, "A2D_none"), fill(pipes + 0x18, "mac_02"), fill(pipes + 0x1C, "dokan_3");

    auto l = g.script();
    save(l, "after").call("evt_seq_mapchange", {name("he1_02"), name("doa9")});
    const uint32_t happens = l.end();
    auto c = g.script();
    save(c, "called");
    const uint32_t called = c.end();
    const uint32_t first = g.text("man_1"), second = g.text("man_2"), list = g.data.word(first);
    for (uint32_t v : {(uint32_t)-240000000 + 1536, second, 20u, 0u}) g.data.word(v);

    auto s = g.script();
    s.call("evt_door_set_map_door_descs", {doors, 1}).call("evt_door_set_dokan_descs", {pipes, 1});
    s.op(26, {kStory, 10}).call("evt_door_enable_disable_map_door_desc", {0, name("doa1_l")});           // if story < 10
    save(s, "below").op(32), save(s, "above").op(33);                                                    // else
    s.op(24, {kStory, 60}), save(s, "never both").op(26, {kStory, 50}), save(s, "never").op(33).op(33);   // two tests that exclude each other
    s.op(24, {kDone + 527, 0}), save(s, "flag").op(33);
    s.call("evt_mobj_thako", {0, name("box"), 750, -5, 150, 0, 0, 22, kDone + 527});
    s.op(34, {kStory}).op(36, {5}), save(s, "five").op(43, {7}).op(43, {9}), save(s, "seven or nine").op(46).op(47, {20, 30}), save(s, "twenties").op(42), save(s, "all others").op(49);
    s.op(50, {kLocal, list}).op(62, {kLocal}).op(5, {0}).op(63, {kLocal + 1}).op(24, {kLocal + 1, 0}).op(7).op(33).op(63, {kLocal + 2}).call(kStranger, {kLocal + 1}).call("evt_npc_entry", {kLocal + 1, 0, 0});
    s.call("evt_npc_set_position", {kLocal + 1, kLocal + 2, 0, 0}).op(6);                                 // a list up to a 0
    s.op(50, {kLocal + 3, 5}).op(5, {3}).op(53, {kLocal + 3, 100}).op(6), save(s, "counted", kLocal + 3);
    s.call(kAsks, {kLocal + 3}).op(24, {kLocal + 3, 1}), save(s, "asked").op(33);
    s.op(93, {called}).call(kStranger, {0, happens});
    s.call("evt_sub_get_mapname", {0, kLocal + 4}).op(12, {kLocal + 4, name("he1_01")}), save(s, "its own").op(32), save(s, "another's").op(33);
    s.op(27, {kStory, 400}).op(2).op(33), save(s, "not at the end");
    s.op(26, {kStory, 100}).op(50, {kStory, 100}).op(33), save(s, "from 100");
    const uint32_t start = s.end();
    auto e = g.script();
    const uint32_t empty = e.op(5, {0}).op(6).end();

    const recomp::Program program = g.program({{"he1_01", start}, {"he1_02", empty}});
    Rooms rooms;
    std::string err;
    Room r;
    check(rooms.open(program, g.map, err) && rooms.names().size() == 2 && rooms.read("he1_01", r) && r.file == "file_he1_01", "the rooms of a program and their files " + err);
    check(!rooms.read("he9_99", r), "a room that it doesn't have");
    if (!rooms.read("he1_01", r)) return;
    const auto is = [&](const char* n, int from, int to) { const Thing* t = find(r, n); return t && during(t->when, from, to) && t->when.sure; };
    check(is("below", 0, 9) && is("above", 10, kEnd) && is("never both", 60, 60) && !find(r, "never"), "what is there when the story has come so far");
    check(is("five", 5, 5) && find(r, "seven or nine") && find(r, "seven or nine")->when.story.count() == 2 && find(r, "seven or nine")->when.story[9] && is("twenties", 20, 30) && find(r, "all others")->when.story.count() == kStorySteps - 14, "one of several cases");
    const Thing* t = find(r, "flag");
    check(t && t->when.flags == std::vector<When::Flag>{{527, false}} && t->when.sure, "as long as a flag isn't set");
    t = find(r, "box");
    check(t && t->kind == Thing::Chest && t->item == 22 && t->flag == 527 && t->placed && t->place[0] == 750 && t->place[1] == -5 && t->when.flags.empty(), "a chest: where, what is in it, and what says that it is open");
    t = find(r, "man_1");
    const Thing* u = find(r, "man_2");
    check(t && u && t->place[0] == 1.5f && u->place[0] == 20 && u->kind == Thing::Person && !find(r, ""), "people from a list");
    check(find(r, "counted") && find(r, "counted")->place[0] == 305, "a place that is worked out");
    check(find(r, "asked") && !find(r, "asked")->when.sure && find(r, "called") && find(r, "called")->when.sure, "what isn't known is said");
    check(find(r, "after") && find(r, "after")->when.later && !find(r, "called")->when.later, "what comes later, too");
    check(find(r, "its own") && !find(r, "another's"), "a script that several rooms share knows where it is");
    check(is("not at the end", 0, 400) && find(r, "from 100") && during(find(r, "from 100")->when, 100, 400), "after an end, and after the story went on");
    check(r.ways.size() == 3 && r.ways[0].kind == Way::Door && r.ways[0].name == "doa1_l" && r.ways[0].other == "doa1_r" && r.ways[0].room == "he1_02" && r.ways[0].door == "doa2_l" && !r.ways[0].row, "a door and where it leads");
    check(r.ways[0].switches.size() == 1 && !r.ways[0].switches[0].on && during(r.ways[0].switches[0].when, 0, 9), "and when it is closed");
    check(r.ways[1].kind == Way::Pipe && r.ways[1].direction == 1 && r.ways[1].room == "mac_02" && r.ways[2].kind == Way::Script && r.ways[2].door == "doa9" && r.ways[2].when.later, "a pipe, and a way without a door");

    console::Map less = g.map;
    less.erase("evt_mobj_blk");
    check(!rooms.open(program, less, err) && err.find("evt_mobj_blk") != err.npos, "a map without a function is refused");
}

}  // namespace

void hud_rooms_tests() {
    scripts();
}
