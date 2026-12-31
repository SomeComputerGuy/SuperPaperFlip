// SPDX-License-Identifier: MPL-2.0
// The player's changes to the game: found by the names in a program's map, and what they do to the registers.
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "recomp/program.h"
#include "runtime.h"
#include "system/machine.h"
#include "system/mods.h"
#include "system/scenes.h"
#include "system_test.h"

namespace {

constexpr uint32_t kCode = 0x80100000, kEach = 0x2000, kPouch = 0x80600000, kStory = 0x80601000, kEnemy = 0x80602000,
                   kPlayer = 0x80604000, kMario = 0x80608000, kSeq = 0x80609000;

uint32_t at(const console::Map& map, const char* function, uint32_t offset) { return map.at(function) + offset; }

void game_changes(const console::Map& map, const std::map<uint32_t, PpcFunc>& sites) {
    Cpu c = {};
    const auto run = [&](const char* function, uint32_t offset) { sites.at(at(map, function, offset))(&c); };
    mods::set_option("skip_fade", 1);
    c.r[3] = 1, c.r[4] = 750;
    run("seq_logoMain", 0x128);
    check(c.r[3] == 18 && c.r[4] == 1, "the first screen is black at once");
    mods::set_option("intro_skip", 1);
    c.r[4] = 0x80000000, c.r[5] = 0x80000010;
    run("seq_loadMain", 0x8C);
    check(!strcmp((const char*)ppc_ptr(c.r[4]), "mac_02") && !c.r[5] && ld32(kStory) == 2, "a new game starts in Flipside");
    mods::set_option("instant_text", 1);
    c.r[3] = 0x20;
    run("msgMain", 0x1C4);
    bool good = c.r[3] == 0x24;
    c.r[3] = 0x80;
    run("msgMain", 0x3C0);
    check(good && c.r[3] == 0x80, "a page is written at once where the text allows it");

    constexpr uint32_t kStack = 0x80606000, kText = 0x80607000;
    c.r[1] = kStack;
    const auto one = [&](const char* text, uint32_t cancel, bool korean = false) {
        strcpy((char*)ppc_ptr(kText), text);
        c.r[0] = cancel, c.r[15] = korean ? 0 : kText;
        st32(kStack + 0x70, korean ? kText : 0);
        run("msgReadTags", korean ? 0x11C8 : 0xE5C);
        return (int)c.r[0];
    };
    check(one("\nYes\nNo", -1u) == -1, "button 1 does what the game says");
    mods::set_option("one_is_no", 1);
    check(one("\nYes\nNo", -1u) == 1 && one("\nJa\nNein", -1u) == 1 && one("\n\xEC\x98\x88\n\xEC\x95\x84\xEB\x8B\x88\xEC\x9A\x94", -1u, true) == 1, "button 1 answers No");
    check(one("\nTrue\nFalse", -1u) == -1 && one("\nYes\nNo\nMaybe", -1u) == -1 && one("\nYes\nNo", 3) == 3, "but only to Yes and No");
}

void cheats(const console::Map& map, const std::map<uint32_t, PpcFunc>& sites) {
    Cpu c = {};
    const auto run = [&](const char* function, uint32_t offset) { sites.at(at(map, function, offset))(&c); };
    const auto r = [&](const char* function, uint32_t offset, int reg, uint32_t value) { return c.r[reg] = value, run(function, offset), c.r[reg]; };
    const char* const names[] = {"cheat_hp", "cheat_hits", "cheat_flip", "cheat_strike", "cheat_keep", "cheat_coins", "cheat_shop", "cheat_moon", "cheat_status", "cheat_clock", "cheat_tokens"};
    for (const char* name : names) mods::set_option(name, 1);
    mods::set_option("cheat_pickup", 10), mods::set_option("cheat_xp", 5), mods::set_option("cheat_speed", 150);
    check(r("pouchAddHp", 0, 3, -5) == (uint32_t)-5 && r("mobj_blk", 0x444, 3, 1) == 1 && r("npcHandleHitXp", 0x98, 31, 100) == 100, "cheats need their main switch");
    mods::set_option("cheats", 1);

    check(!r("pouchAddHp", 0, 3, -5) && r("pouchAddHp", 0, 3, 5) == 5, "HP is only added");
    check(!r("marioCheckIfCanTakeDamage", 0x164, 3, 1), "the player can't be hit");
    check(r("pouchMain", 0x18, 3, 0) == 1 && r("pouchMain", 0x60, 3, 0) == 1, "the flip gauge stays full");
    c.r[24] = kEnemy;
    const auto left = [&](uint32_t tribe, uint32_t damage) { return st32(kEnemy + 0x49C, tribe), c.r[23] = damage, r("npcTakeDamage", 0xBFC, 0, 7); };
    check(!left(1, 1) && left(1, 0) == 7 && left(270, 1) == 7 && left(204, 1) == 7 && !left(338, 1), "one hit is enough, but not for bosses");
    run("pausewinUpdate", 0x4F0);
    check(c.cr[0] == 1, "a used item is kept");
    st32(kPouch + 0x1C, 5), st32(kPouch + 0x688, 5);
    run("pouchMain", 0);
    check(ld32(kPouch + 0x1C) == 999 && ld32(kPouch + 0x688) == 9999, "coins and tokens are full");
    check(r("mobj_blk", 0x444, 3, 1) == 10 && r("npcHandleHitXp", 0x98, 31, 100) == 500 && r("npcHandleHitXp", 0x98, 31, -100) == (uint32_t)-100, "coins and points are multiplied");
    check(!r("evt_shop_howzit_select_item", 0x1B8, 5, 30) && !r("evt_choco_machine_get_bar", 0x110, 5, 50) && !r("select_disp", 0x850, 5, 30), "shops are free");
    check(r("evt_shop_wait_coin_sfx", 0x30, 3, 994) == 999, "a shop waits for no coins that are given back");
    mods::set_option("cheat_coins", 0);
    st32(kPouch + 0x1C, 30), run("pouchMain", 0);
    check(r("evt_shop_wait_coin_sfx", 0x30, 3, 30) == 999 && r("evt_shop_wait_coin_sfx", 0x30, 3, 25) == 25, "nor for those of a free item, but for those that are paid");
    c.f[31].ps0 = 2;
    run("marioSpeedFactor", 0x98);
    check(c.f[31].ps0 == 3, "the player is faster");
    check(r("marioStatusApplyStatuses", 0, 3, 0x3F) == 0x20 && !r("marioStatusApplyStatuses", 0, 3, 0x10000), "bad effects stay away");
    run("hudMain", 0x468);
    check(c.cr[2] == 1, "the clock of the Pit stands still");

    c.r[31] = kPlayer;
    const auto jump = [&](uint32_t buttons, float rise) {
        st32(kPlayer + 0x30C, buttons << 16), stf32(kPlayer + 0xCD8, 5), stf32(kPlayer + 0xCE0, rise);
        c.f[1].ps0 = 1, c.f[0].ps0 = rise;
        run("marioJump", 0xA8), run("marioJump", 0x1D4);
        return c.f[1].ps0 == 0 && c.f[0].ps0 == 3;
    };
    check(jump(0x100, 2) && !jump(0, 2) && !jump(0x100, 8), "the player rises while the button is held");
}

void hands(const console::Map& map, const std::map<uint32_t, PpcFunc>& sites) {
    Cpu c = {};
    input::Remote remote, given;
    const auto pressed = [&](const char* function, uint32_t offset, uint32_t channel = 0) { return c.r[3] = 0, c.r[0] = channel, sites.at(at(map, function, offset))(&c), c.r[3]; };
    const auto page = [&] { return pressed("msgMain", 0x390) || pressed("msgWindow_Main", 0x320) || pressed("msgWindow_Clear_Main", 0x168); };
    const auto step = [&](int times = 1) {
        int pages = 0;
        for (int i = 0; i < times; i++) given = scenes::read(remote), console::machine.remote.held = given.buttons, scenes::after_field(), pages += page();
        return pages;
    };
    const auto sequence = [](uint32_t now, uint32_t next) { st32(kSeq, now), st32(kSeq + 4, next); };
    const auto held_by = [](uint8_t scripts) { st8(kMario + 0x35, scripts); };
    const auto ask = [&](uint32_t before) {
        st32(kCode + 0x40, before);
        c.lr = kCode + 0x4C;
        sites.at(at(map, "wpadGetButtonsHeldRepeat", 0))(&c);
    };
    sequence(2, 2), held_by(0);
    remote.buttons = input::kA;
    step(40);
    check(!scenes::fast() && given.buttons == input::kA, "the button turns while the player moves");
    held_by(1);
    step(10);
    check(!scenes::fast() && given.buttons == input::kA, "and shortly after, as turning holds him, too");
    step(40);
    check(scenes::fast() && !given.buttons, "in a scene it makes it faster and does not turn");
    check(step(10) == 5, "the pages of its text turn");
    ask(0x7C7D1B78), step();
    check(scenes::fast(), "the player's own step is no question");
    ask(0), step();
    check(!scenes::fast() && !step(3), "a question waits for the player");
    step(20);
    check(scenes::fast(), "after the answer it goes on");
    sequence(3, 2), held_by(0), step(5), sequence(2, 3), step(5), sequence(3, 3), step(5);
    check(scenes::fast(), "also to the next room");
    sequence(2, 2), step();
    check(!scenes::fast() && !given.buttons, "the player moves again, and the held button does nothing");
    held_by(1), step();
    check(scenes::fast(), "until the next scene");
    scenes::stop(), step(50);
    check(!scenes::fast(), "a loaded state ends it");
    remote.buttons = 0, step(), remote.fast = true, step(2);
    check(scenes::fast() && !given.fast, "its own button works at once");
    remote.fast = false, step(), held_by(0), step();

    const uint32_t next_map = map.at("nextMap"), title = map.at("titleName");
    st32(next_map, 1), st32(next_map + 4, 1);
    scenes::to_title(), sequence(3, 2), step(3);
    check(ld32(kSeq + 4) == 2 && !(scenes::state() & scenes::kInRoom), "the way back to the title waits for the next room");
    sequence(2, 2), step();
    check(ld32(kSeq + 4) == 3 && ld32(next_map) == title && ld32(next_map + 4) == 0, "and leaves it as the game itself does");
    sequence(2, 2), step(5);
    check(ld32(kSeq + 4) == 2 && scenes::state() & scenes::kInRoom, "once");
    scenes::to_title(), sequence(1, 1), step(), sequence(2, 2), step();
    check(ld32(kSeq + 4) == 2, "but not from the title");

    remote.buttons = input::kOne | input::kTwo;
    check(step(20) == 10, "text runs while 1 and 2 are held");
    remote.buttons = input::kTwo;
    check(!step(20), "but not with one of them");
    const auto again = [&](int times) {
        int n = 0;
        for (int i = 0; i < times; i++) step(), n += pressed("wpadGetButtonsPressed", 0x10) == input::kTwo;
        return n;
    };
    check(!again(80), "a held button is pressed once");
    mods::set_option("hold_again", 1);
    remote.buttons = 0, step(), remote.buttons = input::kTwo;
    check(!again(23) && again(80) == 10, "or again and again, if the player wants that");
    check(!pressed("wpadGetButtonsPressed", 0x10, 0x840), "not on another Remote");
    bool answered = false;
    for (int i = 0; i < 40; i++) ask(0), answered |= again(1);
    check(!answered, "a question gets no answer from it");
    mods::set_option("hold_again", 0);
    remote.buttons = 0, step(10);
}

}  // namespace

void mods_tests() {
    console::Map map = {{"pouch", kPouch}, {"story", kStory}, {"player", kMario}, {"nowSeq", kSeq}, {"nextMap", kSeq + 0x10}, {"titleName", kSeq + 0x20}};
    for (const mods::Place& k : mods::kPlaces) map.insert({k.function, kCode + kEach * (uint32_t)map.size()});
    const auto program = [&](uint32_t wrong, bool other = false) {
        recomp::Section text{kCode, true, std::vector<uint8_t>(kEach * (map.size() + 1))};
        for (const mods::Place& k : mods::kPlaces) {
            const uint32_t a = at(map, k.function, other && k.other ? k.other : k.offset), code = a == wrong ? 0 : k.code;
            for (int i = 0; i < 4; i++) text.bytes[a - kCode + i] = (uint8_t)(code >> (24 - 8 * i));
        }
        recomp::Program p;
        p.add(std::move(text));
        return p;
    };
    std::vector<recomp::Site> found;
    std::string err;
    check(mods::find_sites(program(0), map, found, err) && found.size() == mods::kPlaces.size(), "the places for the player's changes are found " + err);
    std::vector<recomp::Site> none;
    check(!mods::find_sites(program(at(map, "msgMain", 0x1C4)), map, none, err) && err.find("msgMain") != err.npos, "a program with other code is refused");
    console::Map less = map;
    less.erase("seq_loadMain");
    check(!mods::find_sites(program(0), less, none, err) && err.find("seq_loadMain") != err.npos, "a map without a function is refused");

    mods::set_option("skip_fade", 0);
    Cpu before = {};
    for (int i = 0; i < 32; i++) before.r[i] = 0x80600000 + 0x100 * i, before.f[i] = {1.5 + i, 2.5 + i}, before.cr[i] = i & 1;
    std::vector<uint8_t> memory(ppc_ptr(kPouch), ppc_ptr(kPouch) + 0x8000);
    bool same = true;
    for (const recomp::Site& s : found) {
        Cpu c = before;
        s.run(&c);
        same &= !memcmp(&c, &before, sizeof c);
    }
    check(same && !memcmp(memory.data(), ppc_ptr(kPouch), memory.size()), "with every switch off nothing changes");
    check(!mods::set_option("no such switch", 1), "an unknown switch is refused");

    std::map<uint32_t, PpcFunc> sites;
    for (const recomp::Site& s : found) sites[s.address] = s.run;
    check(mods::find_sites(program(0, true), map, found, err), "they are found where other versions have them " + err);
    for (const recomp::Site& s : found) sites[s.address] = s.run;
    game_changes(map, sites);
    cheats(map, sites);
    hands(map, sites);
    for (const char* name : {"cheats", "intro_skip", "instant_text", "one_is_no"}) mods::set_option(name, 0);
    mods::set_option("skip_fade", 1);
}
