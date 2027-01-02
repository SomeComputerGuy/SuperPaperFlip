// SPDX-License-Identifier: MPL-2.0
// What the second screen knows of the game, read from a memory that is made here, and what every display shows then.
#include <cstring>
#include <string>
#include <vector>

#include "hud/live.h"
#include "hud/plan.h"
#include "runtime.h"
#include "system/health_bars.h"
#include "system/remote.h"
#include "system_test.h"

namespace {

using namespace hud;

// ---- the game's memory

constexpr uint32_t kBase = 0x80620000;
struct Memory {
    Addresses at{};
    uint32_t end = kBase;
    uint32_t block(uint32_t size) {
        const uint32_t a = end;
        memset(ppc_ptr(a), 0, size);
        return end += (size + 31) & ~31u, a;
    }
    uint32_t work(uint32_t Addresses::*of, uint32_t size) {  // a pointer to one
        const uint32_t a = block(size);
        return st32(at.*of = block(4), a), a;
    }
    uint32_t player = at.player = block(0x1490), bag = at.bag = block(0x68C), global = at.global = block(0x800), sequence = at.sequence_work = block(16);
    uint32_t home = work(&Addresses::home, 8), pause = work(&Addresses::pause, 0x40), plus = work(&Addresses::plus_menu, 0x88), search = work(&Addresses::search, 8), level_up = work(&Addresses::level_up, 12),
             charm = work(&Addresses::charm, 4), bars = work(&Addresses::bars, 0x38), doors = work(&Addresses::doors, 0x57C), windows = work(&Addresses::windows, 7 * 0x48), own_hud = work(&Addresses::own_hud, 0x64),
             fades = work(&Addresses::fades, 0x25C), actions = work(&Addresses::actions, 8), effects = work(&Addresses::effects, 8), files = work(&Addresses::save_files, 0x58),
             camera = block(0x20);
    Memory() {
        at.room = global + 0x44, at.story = global + 0x140;
        at.sequence = block(4), at.next_sequence = block(4), at.system_level = block(4), at.cameras = block(4 * 15);
        at.shapes = at.people = at.objects = at.items = at.shops = at.lifts = block(4);
        for (int i = 0; i < 15; i++) st32(at.cameras + 4 * i, camera);
        go(kGame, 1), room("he1_01");
    }
    void go(int32_t sequence_now, int32_t stage) { st32(at.sequence, sequence_now), st32(at.next_sequence, sequence_now), st32(sequence + 4, stage); }
    void room(const char* name) { strcpy((char*)ppc_ptr(at.room), name); }
    uint32_t fade(int i, uint32_t kind, uint32_t colour, float closed, uint16_t flags = 1) {
        const uint32_t f = fades + 8 + 0x90 * i;
        return st16(f, flags), st32(f + 4, kind), st32(f + 0x18, colour), stf32(f + 0x2C, closed), f;
    }
    Moment moment() const { return read(at).moment; }
};

void bosses() {
    Memory m;
    st32(m.at.people = m.block(4), m.block(12));
    const uint32_t work = ld32(m.at.people), list = m.block(6 * 0x748), tribes = m.at.tribes = m.block(535 * 0x68);
    for (uint32_t i = 0; i < 535; i++) st32(tribes + 0x68 * i + 8, 1000 + i);
    st32(work + 4, 6), st32(work + 8, list);
    const auto put = [&](uint32_t i, uint32_t tribe, int32_t most, int32_t hp) {
        const uint32_t e = list + i * 0x748;
        return memset(ppc_ptr(e), 0, 0x748), st32(e + 8, 1), st32(e + 0x49C, tribe), st32(e + 0x4EC, most), st32(e + 0x4F0, hp), e;
    };
    put(0, 7, 10, 5), put(1, 270, 20, 20), st32(put(2, 286, 30, 10) + 0x46C, 0x20000), put(3, 293, 80, 50), put(4, 318, 40, 33), put(5, 318, 40, 0);
    State s = read(m.at);
    check(s.bosses[0].card == 1318 && s.bosses[0].hp == 33 && s.bosses[0].most_hp == 40 && !s.bosses[1].card, "only a boss that was hit and is seen, not its copies");
    st32(put(0, 313, 99, 99) + 0x51C, 4), st32(put(1, 280, 99, 99) + 0x51C, 2), put(2, 325, 16, 9), put(4, 7, 10, 5);
    s = read(m.at);
    check(s.bosses[0].hp == 4 && s.bosses[0].most_hp == 9 && s.bosses[1].hp == 4 && s.bosses[1].most_hp == 6 && s.bosses[2].hp == 9, "those who count hits, and the heads of the Underchomp");
    st32(work + 4, 1);
    std::string differ;
    int all = 0;
    for (uint32_t tribe = 257; tribe <= 337; tribe++) {
        const uint32_t e = put(0, tribe, 50, 20);
        st32(e + 0x510, 1), st32(e + 0x51C, 3), st32(e + 0x52C, 1);
        const health_bars::Health bar = health_bars::health(e);
        s = read(m.at);
        const bool page = s.bosses[0].card, same = page ? s.bosses[0].hp == bar.now && s.bosses[0].most_hp == bar.most && s.bosses[0].card == 1000 + (int)tribe : !bar.now || !health_bars::is_boss(tribe);
        all += page;
        if (!same) differ += ' ' + std::to_string(tribe);
    }
    check(differ.empty() && all == 31, "the page and the bars in the picture agree on all of them: " + std::to_string(all) + differ);
}

void counters() {
    Memory m;
    const auto bag = [&](uint32_t o, int32_t v) { st32(m.bag + o, v); };
    bag(4, 3), bag(8, 5), bag(0xC, 17), bag(0x10, 25), bag(0x14, 80), bag(0x18, 43210), bag(0x1C, 321), bag(0x688, 44);
    st16(m.bag + 0x20, 0x34), st16(m.bag + 0x60, 0x41), st16(m.bag + 0x62, 0x4B);
    st8(m.bag + 0xB4, 1), st8(m.bag + 0xB8, 1), st8(m.bag + 0xC4, 1), st16(m.bag + 0xC6, 220), st8(m.bag + 0xC8, 1), st16(m.bag + 0xCA, 222);
    st32(m.bag + 0x30C, 6), st32(m.bag + 0x328 + 28, 1);
    State s = read(m.at);
    check(s.level == 3 && s.attack == 5 && s.hp == 17 && s.most_hp == 25 && s.flip == 80 && s.score == 43210 && s.coins == 321 && s.tokens == 44, "the counters are read");
    check(s.next_score == 40000, "the score for level 4");
    bag(4, 1);
    const int32_t second = read(m.at).next_score;
    bag(4, 99);
    check(second == 10000 && !read(m.at).next_score, "and those for 2 and after the last");
    check(s.items[0] == 0x41 && s.items[1] == 0x4B && !s.items[2] && s.key_items[0] == 0x34 && s.maps_owned[0] == 6 && s.cards[7] == 1, "items, maps and cards");
    check(s.characters == 3 && s.pixls == 5, "characters and Pixls that can be chosen");

    stf32(m.player + 0x5C, 12.5f), stf32(m.player + 0x64, -40), st8(m.player + 0x38, 2), st32(m.player + 0x1488, 222), st32(m.player + 0x120, 4), st32(m.camera, 0x4000), st16(m.camera + 0xA, 1);
    st32(m.at.story, 58), strcpy((char*)ppc_ptr(m.global + 0x64), "doa1_l"), strcpy((char*)ppc_ptr(m.global + 0xA4), "mac_02");
    st32(m.global + 0x144 + 4 * 13, 1u << 5), st8(m.global + 0x544 + 351, 9);
    s = read(m.at);
    check(s.place[0] == 12.5f && s.place[2] == -40 && s.character == 2 && s.pixl == 222 && s.deep, "where the player is, who it is, and 3D");
    check(!strcmp(s.room, "he1_01") && !strcmp(s.door, "doa1_l") && !strcmp(s.before, "mac_02") && s.story == 58 && s.card && s.flag(421) && !s.flag(420) && !s.flag(5000) && s.numbers[351] == 9, "room, story and flags");
    st32(m.camera, 0);
    check(!read(m.at).card, "after the title comes the first scene of the chapter, with the same flag");

    std::string parts;
    for (const char* room : {"he1_01", "mi4_15", "ta2_04", "sp3_01", "gn4_01", "wa1_27", "an1_02", "ls4_13", "mac_02", "mg1_01", "dan_01", "he9_01"}) m.room(room), s = read(m.at), parts += std::to_string(s.chapter()) + std::to_string(s.part()) + " ";
    check(parts == "11 24 32 43 54 61 71 84 00 00 00 00 ", "chapters and their parts");
}

void moments() {
    Memory m;
    const auto during = [&](uint32_t at, int32_t v, Moment is) {
        const uint32_t before = ld32(at);
        st32(at, v);
        const bool good = m.moment() == is;
        return st32(at, before), good && m.moment() == Moment::Play;
    };
    check(m.moment() == Moment::Play && read(m.at).in_room(), "play");
    check(during(m.at.sequence, kNone, Moment::Start) && during(m.at.sequence, kLogo, Moment::Logo) && during(m.at.sequence, kTitle, Moment::Title) && during(m.at.sequence, kFiles, Moment::Files) && during(m.at.sequence, kOver, Moment::Over), "logo, title, files, game over");
    check(during(m.at.sequence, kChange, Moment::Change) && during(m.at.next_sequence, kChange, Moment::Change) && during(m.sequence + 4, 0, Moment::Change), "from room to room");
    check(during(m.home + 4, 0x10 << 16, Moment::Home), "the HOME Menu");
    check(during(m.pause + 0x1C, kPlusMenu, Moment::Menu) && during(m.pause + 0x1C, kItemRuns, Moment::Menu), "menus");
    check(during(m.search + 4, 3, Moment::Search) && during(m.search + 4, 6, Moment::Play), "Tippi's search");
    check(during(m.level_up + 8, 1, Moment::Window) && during(m.charm, 1, Moment::Window), "level-up and charm");
    check(during(m.at.system_level, 2, Moment::Message) && during(m.doors, 0x40 << 16, Moment::Door), "a message, a door");
    check(during(m.bars + 0x34, 1, Moment::Scene) && during(m.player + 0x34, 1 << 16, Moment::Scene), "scenes: the bars, or the player can't act");
    st32(m.camera, 0x4000);
    check(during(m.player + 0x34, 1 << 16, Moment::Play), "but not while the picture turns to 3D");
    const uint32_t w = m.windows + 2 * 0x48;
    st16(w + 2, 1);
    const bool talks = m.moment() == Moment::Talk;
    st32(w + 8, 1);
    check(talks && m.moment() == Moment::Play, "talk, but not what is said in passing");
    st32(m.at.home, 0), st32(m.at.fades, 0x12345678), st32(m.at.cameras, 7), st32(m.actions, 5), st32(m.actions + 4, 0xFFFFFFF0);
    check(m.moment() == Moment::Play, "pointers that lead nowhere");
}

void fades() {
    Memory m;
    m.fade(0, 1, 0x000000FF, 0.25f);
    State s = read(m.at);
    check(s.fade.shape == Fade::kPlain && !s.fade.colour && s.covered == 0.25f, "a black fade");
    m.fade(0, 1, 0xFFFFFFFF, 0.5f);
    s = read(m.at);
    check(s.fade.colour == 0xFFFFFF && s.covered == 0.5f, "a white one");
    m.fade(0, 9, 0, 1);
    s = read(m.at);
    check(s.fade.colour == 0xE6E6E6 && s.covered == 1, "a grey one whatever its colour is");
    m.fade(0, 1, 0xFF, 0.5f), m.fade(1, 0x10002, 0x102030FF, 0.75f);
    s = read(m.at);
    check(s.covered == 0.75f && s.fade.colour == 0x102030, "the second one over it");
    m.fade(1, 1, 0, 0, 0);
    std::string shapes;
    for (uint32_t kind = 1; kind <= 24; kind++) m.fade(0, kind, 0xFF, 0.5f), shapes += std::to_string(read(m.at).fade.shape);
    check(shapes == "001122330011223300223300", "the shapes of all its kinds");
    const uint32_t f = m.fade(0, 8, 0xFF, 0.5f);
    stf32(f + 0x34, 4), stf32(f + 0x40, 0.5f - 4 * 0.25f), stf32(f + 0x48, 2), stf32(f + 0x50, 0.5f - 2 * 0.75f);
    s = read(m.at);
    check(s.fade.x == 0.25f && s.fade.y == 0.75f, "and where it closes");
    m.fade(0, 1, 0, 1, 0), m.fade(3, 26, 0, 1), st32(m.fades + 0x248, 3);
    s = read(m.at);
    check(!s.covered && s.effect == 1, "a moving picture that covers the room");
    m.fade(3, 27, 0, 1);
    const bool opens = read(m.at).effect == 2;
    m.fade(3, 27, 0, 1, 3);
    check(opens && !read(m.at).effect, "and one that opens it");
    m.fade(3, 26, 0, 1, 3), m.fade(2, 34, 0, 1), st32(m.fades + 0x248, 2);
    const bool other = read(m.at).effect == 1;
    st32(m.fades + 0x248, 0);
    check(other && !read(m.at).effect, "only the latest one counts");
}

void shown_alone() {
    Memory m;
    const uint32_t list = m.block(2 * 0x2C), name = m.block(32);
    st32(m.effects, 2), st32(m.effects + 4, list), st16(list + 0x2C, 1), st32(list + 0x2C + 0x14, name);
    const auto with = [&](const char* effect) { return strcpy((char*)ppc_ptr(name), effect), read(m.at).show; };
    check(with("kemuri") == State::kNoShow && with("stage_clear") == State::kEnding && with("pure_heart_get") == State::kEnding, "a chapter's end, by its effects");
    st16(list + 0x2C, 0);
    check(read(m.at).show == State::kNoShow, "not by one that is over");
    st16(m.player + 0x2C, 0x44);
    check(read(m.at).show == State::kShow, "the Mega Star");
    st32(m.files + 0x50, 0xFF9900FF), st32(m.files + 0x54, 0xEBFF5CFF), m.go(kFiles, 0);
    const State s = read(m.at);
    check(s.files_ground[0] == 0xFF9900 && s.files_ground[1] == 0xEBFF5C && s.show == State::kNoShow, "the colours below the save files");
}

uint64_t g_sent = 0;
// A state is loaded in the same room, in which a bridge stands elsewhere.
void loaded() {
    Memory m;
    const uint32_t shapes = m.work(&Addresses::shapes, 0x69C), shape = m.block(0x114), corners = m.block(84);
    st32(shapes, 1), st32(shapes + 0x188, 1), st32(shapes + 0x18C, shape), st16(shape + 0xD8, 1), st32(shape + 0xDC, corners);
    const auto stands = [&](float x) { stf32(shape + 0x18, x), stf32(corners, x), stf32(corners + 12, x), stf32(corners + 24, x); };
    const auto now = [] { std::shared_ptr<const Live> live; shown(~0ull, &live); return live; };
    connect(m.at, nullptr), watch(true), stands(100);
    for (int i = 0; i < 60; i++) console::g_on_step();
    const auto before = now();
    stands(300), forget();
    check(before && before->shapes.size() == 1 && before->shapes[0]->box.high[0] == 100 && !now(), "a bridge, and nothing of it when a state is loaded");
    console::g_on_step();
    const auto after = now();
    check(after && after->shapes[0]->box.high[0] == 300 && !after->moves[0], "with the first step it stands where the state has it");
    watch(false), forget(), console::g_on_step = nullptr;
}

void steps() {
    Memory m;
    connect(m.at, [] { return g_sent; });
    console::g_on_step();
    check(!shown(~0ull).steps, "nothing is read as long as nobody looks");
    watch(true);
    const auto step = [&](uint64_t sent, int32_t hp) { g_sent = sent, st32(m.bag + 0xC, hp), console::g_on_step(); };
    step(100, 1), m.fade(0, 1, 0xFF, 1), step(200, 2), m.fade(0, 1, 0xFF, 0), step(300, 3);
    check(!shown(99).steps && shown(100).hp == 1 && shown(199).hp == 1, "a step counts once its picture was drawn");
    const State s = shown(300);
    check(s.hp == 3 && !s.covered && s.went_black && !shown(300).went_black, "a black picture in between is not missed, and told once");
    forget();
    const uint32_t loads = shown(~0ull).loads;
    check(!shown(~0ull).steps && loads, "nothing of before stays when a state is loaded");
    step(400, 4);
    check(shown(400).loads == loads && shown(400).hp == 4, "and it goes on after that");
    watch(false), forget();
    watch(true);
    check(shown(~0ull).loads == loads + 1, "states that were loaded while nobody looked are counted when somebody does");
    watch(false), step(500, 5);
    check(!shown(~0ull).steps, "off again");
    console::g_on_step = nullptr;
}

void addresses() {
    // One function for all of them: at each offset the instructions that a check looks for
    console::Map map;
    recomp::Section code{0x80006000, true, std::vector<uint8_t>(0x14000)}, data{0x80500000, false, std::vector<uint8_t>(0x100)};
    const auto put = [](recomp::Section& s, uint32_t at, uint32_t v) { for (int i = 0; i < 4; i++) s.bytes[at - s.addr + i] = (uint8_t)(v >> (24 - 8 * i)); };
    put(code, 0x80006314, 0x3DA08050), put(code, 0x80006318, 0x61AD8000);  // r13 is 80508000
    const auto small = [&](const char* name, uint32_t at, const char* function, uint32_t offset) {
        const uint32_t f = map.insert({function, 0x80007000 + 0x400 * (uint32_t)map.size()}).first->second;
        map[name] = at, put(code, f + offset, 0x800D0000 | (uint16_t)(at - 0x80508000));
    };
    const auto wide = [&](const char* name, uint32_t at, const char* function, uint32_t high, uint32_t low) {
        const uint32_t f = map.insert({function, 0x80007000 + 0x400 * (uint32_t)map.size()}).first->second;
        map[name] = at, put(code, f + high, 0x3C600000 | (at + 0x8000) >> 16), put(code, f + low, 0x38630000 | (at & 0xFFFF));
    };
    wide("marioWork", 0x8049EE58, "marioKeyOffChk", 0, 4), wide("pouch", 0x804D0428, "pouchMain", 0x20, 0x28), wide("seqWork", 0x804D0D60, "seqMain", 0x34, 0x40), wide("camPtrTbl", 0x804C9F80, "camCheck3d", 0, 8);
    small("gp", 0x80500010, "pausewinUpdate", 0x14), small("seqCurrent", 0x80500014, "seqMain", 0x10), small("seqNext", 0x80500018, "seqMain", 0x14), small("systemLevel", 0x8050001C, "spmarioGetSystemLevel", 0);
    small("homebuttonWp", 0x80500020, "homebuttonMain", 0x18), small("pausewinWp", 0x80500024, "pausewinUpdate", 0xE4), small("pluswinWp", 0x80500028, "pluswinMain", 0x14), small("searchWp", 0x8050002C, "searchMain", 0xFC);
    small("levelUpWp", 0x80500030, "levelUpCheck", 0x10), small("charmWp", 0x80500034, "charmCheck", 0x14), small("caseWp", 0x80500038, "sceneCheck", 0x18), small("evtDoorWp", 0x8050003C, "doorMoving", 0);
    small("windowWp", 0x80500040, "windowCheckOpen", 0), small("hudWp", 0x80500044, "hudMain", 0x168), small("fadeWp", 0x80500048, "fadeIsFinish", 0), small("acWp", 0x8050004C, "acRunning", 0);
    small("npcWp", 0x80500050, "npcGetWorkPtr", 0), small("mobjWp", 0x80500054, "mobjReset", 0x10), small("itemWp", 0x80500058, "itemNameToPtr", 0x18);
    small("seqLoadWp", 0x80500064, "loadMain", 0xB8), small("effWp", 0x80500068, "effNameToPtr", 0x24);
    small("shopWp", 0x80500060, "evt_shop_set_defs", 0x3C), wide("liftWp", 0x818E53D8, "evt_machi_set_elv_descs", 0x58, 0x60), wide("npcTribes", 0x803FC290, "evt_npc_set_property", 0x154, 0x15C);
    uint32_t runs = 0x80006100;
    for (const auto& [name, many] : {std::pair{"evt_mobj_thako", 1}, {"evt_mobj_save_blk", 1}, {"evt_mobj_zyo", 1}, {"evt_mobj_eria_block", 1}, {"evt_mobj_hip_kui", 1}, {"evt_mobj_hunmer_blk", 1}, {"evt_mobj_jumpstand", 1}, {"evt_mobj_jump_kumo", 2}, {"evt_mobj_sui", 2}}) {
        const uint32_t f = map.insert({name, 0x80007000 + 0x400 * (uint32_t)map.size()}).first->second;
        for (uint32_t i = 0; i < (uint32_t)many; i++, runs += 4) put(code, f + 12 * i, 0x3C608000), put(code, f + 12 * i + 4, 0x38030000 | (runs & 0xFFFF)), put(code, f + 12 * i + 8, 0x901E0240);
        put(code, f + 12 * (uint32_t)many, 0x4E800020);
    }
    map["mapWork"] = 0x8050005C, map["mapName"] = 0x804E3F94, map["story"] = 0x804E4090, put(data, 0x80500010, 0x804E3F50);
    recomp::Program program;
    program.add(code), program.add(data);
    Addresses found{};
    std::string err;
    check(find(program, map, found, err) && found.player == 0x8049EE58 && found.fades == 0x80500048 && found.global == 0x804E3F50 && found.room == 0x804E3F94 && found.shops == 0x80500060 && found.lifts == 0x818E53D8, "the addresses are found " + err);
    check(found.chest == 0x80006100 && found.save == 0x80006104 && found.places[0] == 0x80006108 && found.places[8] == 0x80006128, "and what each kind of object runs");
    console::Map other = map;
    other["fadeWp"] += 4;
    check(!find(program, other, found, err) && err.find("fadeWp") != err.npos, "a program that has one elsewhere is refused");
    other = map, other.erase("camCheck3d");
    check(!find(program, other, found, err) && err.find("camCheck3d") != err.npos, "a map without a function is refused");
    other = map, other["story"] += 4;
    check(!find(program, other, found, err), "and one with another global work");
}

// ---- what every display shows

constexpr float kStep = 1 / 60.0f;
struct Screens {
    Device d;
    State s{};
    Plan p;
    Screens() { d.second = d.front = d.level_page = true, d.phase = Device::kPlaying, s.steps = 1, go(kTitle, ""); }
    void go(int32_t sequence, const char* room) {
        s.sequence = sequence, s.stage = 1, s.covered = 0, s.fade = {}, s.show = State::kNoShow, s.held = false, s.effect = 0, s.menu = 0, s.card = s.went_black = false;
        s.files_ground[0] = s.files_ground[1] = sequence == kFiles ? 0xFF9900 : 0;
        s.moment = sequence == kGame ? Moment::Play : sequence == kChange ? Moment::Change : sequence == kTitle ? Moment::Title : sequence == kFiles ? Moment::Files : sequence == kOver ? Moment::Over : Moment::Start;
        strcpy(s.room, room);
    }
    void fade(float closed, uint32_t colour = 0) { s.covered = closed, s.fade = {Fade::kPlain, closed, 0.5f, 0.5f, colour}; }
    const Plan& run(float seconds = 1) {
        for (float t = 0; t < seconds; t += kStep) p = next(p, d, s, kStep), s.steps++, s.went_black = false;
        return p;
    }
    bool shows(Page page, const char* room = "") const { return p.page == page && !strcmp(p.room, room) && (page == Page::Black ? p.black == 1 : p.black == 0); }
};

void one_screen() {
    Screens a;
    a.go(kGame, "he1_01"), a.run();
    const auto nothing = [&](const char* what) {
        a.run(kStep);
        check(!a.p.window() && a.p.black == 1 && !a.p.room[0], std::string("one screen: nothing of a second one, ") + what);
    };
    a.d.second = false, nothing("it was pulled out");
    check(!reads(a.d), "and nothing is read for it");
    a.d.second = true, a.run(kStep);
    check(a.p.window() && a.p.black == 1, "a new window starts black");
    a.run();
    check(a.shows(Page::Level, "he1_01"), "added in the middle of a level, it shows the level");
    a.d.dark = true, a.run(kStep);
    check(a.p.window() && a.shows(Page::Black, "") && a.p.black == 1, "the device was put down: black");
    a.d.dark = false, a.run();
    check(a.shows(Page::Level, "he1_01"), "and in the hand again: the level");
    a.d.on_tv = true, nothing("the app is on the TV");
    check(!reads(a.d), "nor there");
    a.d.on_tv = false, a.run(), a.d.front = false, nothing("the app is not seen");
    check(reads(a.d), "but the game's state is kept");
    a.d.front = true, a.run();
    check(a.shows(Page::Level, "he1_01"), "back from another app");
}

void pages() {
    Screens a;
    a.d.phase = Device::kSetup, a.s.steps = 0, a.run();
    check(a.shows(Page::Title), "the title's page while the app is set up");
    a.d.phase = Device::kStarting, a.run();
    check(a.shows(Page::Title), "and while the game starts");
    a.d.phase = Device::kPlaying, a.s.steps = 1;
    for (const auto& [sequence, page] : {std::pair{(int32_t)kNone, Page::Dark}, {(int32_t)kLogo, Page::Dark}, {(int32_t)kTitle, Page::Title}, {(int32_t)kFiles, Page::Files}}) {
        a.fade(1), a.run(0.2f), a.go(sequence, ""), a.fade(1), a.run(0.2f);
        check(a.p.black == 1, "black with the game before " + std::to_string(sequence));
        a.fade(0.5f), a.run(kStep), a.run(kStep);
        check(a.p.page == page && a.p.black >= 0.5f, "its page comes with the game's fade");
        a.fade(0), a.run();
        check(a.shows(page), "and is there as it ends");
        a.fade(0.4f, 0xFFFFFF), a.run(kStep);
        check(a.p.black == 0.4f, "a fade of another colour too");
    }
    a.fade(0), a.run(), a.fade(0.9f), a.run(kStep), a.fade(1), a.run(kStep), a.fade(0), a.s.files_ground[0] = a.s.files_ground[1] = 0, a.run(kStep);
    check(a.p.black == 1, "once a file was chosen, the save files don't come back for a moment");
    a.run(0.3f), a.d.level_there = false, a.go(kGame, "he1_01"), a.run(0.3f);
    check(a.p.page == Page::Level && a.p.black == 1, "a level's page waits for its maps");
    a.d.level_there = true, a.run();
    check(a.shows(Page::Level, "he1_01"), "and comes as a whole");
    a.d.level_there = false, a.go(kGame, "he2_01"), a.run();
    check(a.shows(Page::Level, "he2_01"), "but not for ever"), a.d.level_there = true;
    a.go(kChange, "aa4_01"), strcpy(a.s.next, "title"), a.fade(1), a.run(0.2f);
    check(a.p.black == 1, "black on the way back to the title");
    a.go(kGame, "title"), a.s.next[0] = 0, a.run();
    check(a.shows(Page::Title), "the title's page again");
    a.go(kGame, "aa4_01"), a.run();
    check(a.shows(Page::Dark), "dark with the book of the opening");
    a.s.door[0] = a.s.next[0] = 0;
    for (const char* room : {"aa3_01", "xyz_01"}) a.go(kGame, room), a.run(), check(a.shows(Page::Black), std::string("black in ") + room);
    for (const auto& [room, story, dark] : {std::tuple{"aa1_01", 0, true}, {"ls4_11", 9, true}, {"ls1_06", 120, true}, {"ls1_01", 356, false}, {"ls4_11", 380, true}, {"ls4_11", 406, false}})
        a.s.story = story, a.go(kGame, room), a.run(), check(a.shows(dark ? Page::Dark : Page::Level, dark ? "" : room), std::string(dark ? "a scene of the story in " : "played: ") + room + " " + std::to_string(story));
    a.s.story = 0;
    for (const char* room : {"he1_01", "mi4_15", "ta2_04", "sp2_01", "gn4_01", "wa1_01", "an1_02", "mac_02", "dan_01"}) a.go(kGame, room), a.run(), check(a.shows(Page::Level, room), std::string("the level's page in ") + room);
    a.go(kGame, "bos_01"), a.run();
    check(a.shows(Page::Level, "bos_01"), "also where only a boss is");
    a.go(kGame, "mg2_01"), a.run();
    check(a.shows(Page::Title), "the title's page in the arcade");
    a.fade(0.5f), a.run(kStep);
    check(a.p.black == 0.5f, "with the game's fades");
    a.go(kGame, "mac_22"), strcpy(a.s.door, "epi_00"), a.run();
    check(a.shows(Page::Black), "black at the end");
    a.go(kOver, "he1_01"), a.run();
    check(a.shows(Page::Black), "and at game over");

    Screens off;
    off.d.level_page = false, off.go(kGame, "he1_01"), off.fade(1), off.s.moment = Moment::Door, off.run();
    check(off.p.page != Page::Level && off.p.black == 1, "with the setting off it is black with the game too");
    off.fade(0), off.s.moment = Moment::Play, off.run();
    check(off.shows(Page::Title), "then the title's page in place of the level's");
    off.s.story = 9, off.go(kGame, "ls4_11"), off.run();
    check(off.shows(Page::Dark), "and the dark one at the castle");
    Screens unknown;
    unknown.d.known = false, unknown.s = {}, unknown.run();
    check(unknown.shows(Page::Title), "the title's page in a game that cannot be read");
}

void doors() {
    Screens a;
    a.go(kGame, "he1_01"), a.run();
    a.s.moment = Moment::Door, a.fade(0.5f), a.run(kStep);
    check(a.p.black == 0.5f && !strcmp(a.p.room, "he1_01"), "the page fades with the room");
    a.fade(1), a.run(kStep), a.go(kChange, "he1_01"), strcpy(a.s.next, "he1_02"), a.fade(1), a.run(kStep);
    check(a.p.black == 1 && !a.p.room[0], "black, and the old room is gone");
    a.fade(0), a.run(0.5f);
    check(a.p.black == 1, "it stays black until the new room is there");
    a.go(kGame, "he1_02"), a.fade(1), a.run(0.1f);
    bool never = !strcmp(a.p.room, "he1_02") && a.p.black == 1;
    a.fade(0.5f), a.run(0.5f);
    check(never && a.p.black == 0.5f, "the new one comes with the game's fade");
    a.fade(0), a.run(kStep);
    check(a.shows(Page::Level, "he1_02"), "and is there");

    a.s.went_black = true, a.go(kChange, "he1_02"), a.s.went_black = true, a.run(kStep);
    check(a.p.black == 1 && !a.p.room[0], "a black picture that was over at once is enough");
    a.go(kGame, "he1_01"), a.run();
    a.go(kChange, "he1_01"), a.fade(0.5f, 0xE6E6E6), a.run(kStep);
    check(a.p.black == 0.5f && a.p.fade.colour == 0xE6E6E6 && !a.p.plain, "a light fade has its own colour");
    a.go(kChange, "he1_01"), a.s.effect = 1, a.run(0.1f);
    const float some = a.p.black;
    a.run(0.4f);
    check(some > 0 && some < 1 && a.p.black == 1, "a moving picture that covers the room");
    a.go(kGame, "he1_02"), a.s.effect = 2, a.run(0.5f);
    check(a.shows(Page::Level, "he1_02"), "and opens the next");

    a.go(kGame, "he1_03"), a.run(kStep);
    bool old = a.p.black < 1 && !strcmp(a.p.room, "he1_02");
    a.run();
    check(old && a.shows(Page::Level, "he1_03"), "a room that changes without a fade is changed in our own black");
    a.go(kGame, "he1_03"), a.fade(1), a.run(kStep), a.s.card = true, a.fade(0), a.run(0.5f);
    check(a.p.black == 1 && a.p.wants_game, "black before a chapter's title");
    a.d.game_there = true, a.run();
    check(a.shows(Page::Game), "and the title, as on the first display");
    a.fade(0.5f, 0xFFFFFF), a.run(kStep);
    check(!a.p.black, "its fades are in the picture");
    a.go(kGame, "he1_03"), a.fade(1, 0xFFFFFF), a.run(kStep), a.fade(0.5f, 0xFFFFFF), a.run(kStep);
    check(a.p.page == Page::Level && !a.p.plain && a.p.fade.closed == 0.5f, "the page comes with the game's fade after it");
    a.fade(0), a.run();
    check(a.shows(Page::Level, "he1_03"), "and back");
}

void shows() {
    Screens a;
    a.go(kGame, "he1_02"), a.run();
    a.s.show = State::kShow, a.run(kStep);
    check(a.p.page == Page::Level && !a.p.black && a.p.wants_game, "the Mega Star: the page stays until the game's picture is there");
    a.d.game_there = true, a.run(kStep);
    check(a.shows(Page::Game), "then that one at once");
    a.s.show = State::kNoShow, a.run();
    check(a.shows(Page::Level, "he1_02") && !a.p.wants_game, "and the page again after it");
    a.s.show = State::kEnding, a.s.held = true, a.run(), a.s.show = State::kNoShow, a.run();
    check(a.shows(Page::Game), "the end of a chapter goes on until the player can act");
    a.s.held = false, a.run();
    check(a.shows(Page::Level, "he1_02"), "then it is over");
}

void loads() {
    Screens b;
    b.go(kGame, "he1_01"), b.run(), b.s.loads++, b.s.steps = 0, b.run(kStep);
    check(b.p.black == 1 && !b.p.room[0], "a state was loaded: black at once, and nothing of before");
    b.s.steps = 1, b.go(kGame, "ta1_01"), b.run();
    check(b.shows(Page::Level, "ta1_01"), "then the page of its room");
}

void figures() {
    Screens a;
    a.s.hp = 20, a.s.most_hp = a.s.shown_most_hp = 25, a.s.coins = 200, a.s.score = 5000, a.s.next_score = 10000, a.s.shown_hp = 12, a.s.shown_score = 4000, a.s.shown_coins = 120;
    a.go(kGame, "he1_02"), a.run();
    const Figures f = a.p.figures;
    check(f.chapter == 1 && f.part == 1 && f.hp == 12 && f.most_hp == 25 && f.score == 4000 && f.next_score == 10000 && f.coins == 120, "the numbers as the game counts them up");
    bool rises = true;
    int32_t last = 0;
    for (int32_t coins : {120, 140, 160, 200}) {
        a.s.shown_coins = coins, a.s.moment = coins == 140 ? Moment::Scene : Moment::Play, a.run(kStep);
        rises &= a.p.figures.coins == coins && coins >= last, last = coins;
    }
    check(rises, "also while the game's own are away: they never run back");

    const State before = a.s;
    a.d.level_page = false;
    bool kept = true;
    int seen = 0;
    for (int i = 0; i < 60; i++) {
        a.p = next(a.p, a.d, a.s, kStep);
        if (a.p.page == Page::Level) seen++, kept &= a.p.figures.coins == 200 && a.p.figures.chapter == 1;
    }
    check(seen > 1 && kept && a.shows(Page::Title), "the page goes with its numbers when it is switched off");
    a.s = before, a.fade(0.5f), a.d.level_page = true, a.run(), a.d.level_page = false, a.run(kStep);
    check(a.p.page == Page::Level && a.p.black >= 0.5f, "and in the middle of a fade it doesn't get brighter");
    a.fade(0), a.s.loads = 3, a.run(kStep);
    check(a.p.black == 1, "another moment of the game starts black");
    a.run(), a.d.level_page = true, a.run(kStep);
    check(a.p.page == Page::Title && a.p.black < 1, "switched on: the title fades, it isn't cut");
    a.run();
    check(a.shows(Page::Level, "he1_02"), "and the page comes");

    a.go(kGame, "ta2_01"), a.run(kStep);
    check(!strcmp(a.p.room, "he1_02") && a.p.black < 1 && a.p.figures.chapter == 1, "the chapter changes with the room, not before");
    a.run();
    check(a.p.figures.chapter == 3 && a.p.figures.part == 2, "and then it does");
}

void menus() {
    Screens a;
    a.go(kGame, "he1_01"), a.run();
    for (int32_t menu : {(int32_t)kPlusMenu, (int32_t)kMinusMenu, (int32_t)kQuickMenu}) {
        a.s.menu = menu, a.s.moment = Moment::Menu, a.run();
        check(a.shows(Page::Level, "he1_01") && a.p.dim == 1, "darker behind the game's menu " + std::to_string(menu));
    }
    a.s.menu = kNewPixl, a.run();
    check(!a.p.dim, "but not while what was chosen is done");
    a.go(kGame, "he1_01"), a.s.moment = Moment::Home, a.run();
    const bool home = a.p.dim == 1;
    check(home, "behind the HOME Menu");
    a.go(kGame, "he1_01"), a.run(), a.d.menu = true, a.run(kStep);
    check(a.p.page == Page::Level && a.p.black > 0 && a.p.black < 1, "our menu: the page fades out");
    a.run();
    check(a.p.page == Page::Title && !a.p.black && !a.p.dim && a.p.touch == Touch::None, "and the cast comes");
    a.d.menu = false, a.run();
    check(a.shows(Page::Level, "he1_01") && !a.p.black && a.p.touch == Touch::All, "until it is closed");
    a.s.sequence = kChange, a.s.covered = 1, a.run(), a.d.menu = true, a.run();
    check(a.p.page == Page::Title && !a.p.black, "also where the game itself is dark");
    a.d.menu = false, a.go(kGame, "he1_01"), a.run();
    for (Moment m : {Moment::Talk, Moment::Scene, Moment::Search}) a.s.moment = m, a.run(), check(a.shows(Page::Level, "he1_01") && !a.p.dim, "a scene changes nothing");
    for (Moment m : {Moment::Message, Moment::Window}) a.s.moment = m, a.run(), check(a.shows(Page::Level, "he1_01"), "the world stands still");
}

}  // namespace

void hud_tests() {
    bosses();
    counters();
    moments();
    fades();
    steps();
    loaded();
    addresses();
    one_screen();
    pages();
    shown_alone();
    doors();
    shows();
    loads();
    figures();
    menus();
}
