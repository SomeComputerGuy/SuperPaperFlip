// SPDX-License-Identifier: MPL-2.0
// The player's changes to the game: found by the names in a program's map, and what they do to the registers.
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <set>
#include <utility>
#include <vector>

#include "guest_map.h"
#include "recomp/program.h"
#include "runtime.h"
#include "system/captions.h"
#include "system/health_bars.h"
#include "system/item_names.h"
#include "system/machine.h"
#include "system/map_hold.h"
#include "system/mods.h"
#include "system/scenes.h"
#include "system_test.h"

namespace {

constexpr uint32_t kCode = 0x80100000, kEach = 0x2000, kPouch = 0x80600000, kStory = 0x80601000, kEnemy = 0x80602000,
                   kPlayer = 0x80604000, kNpcs = 0x80608000, kRoom = 0x80608100, kText2 = 0x8060B000, kMario = kPlayer, kSeq = 0x8060C000, kDoors = 0x8060D000;

uint32_t at(const console::Map& map, const char* function, uint32_t offset) { return map.at(function) + offset; }

bool g_can = true;
int g_heard = 0;
uint32_t g_sound_at = 0, g_can_at = 0, g_bytes = 0;
std::string g_last_sound;
void heard(Cpu* c) { g_last_sound = (const char*)ppc_ptr(c->r[3]), g_heard += c->pc == g_sound_at && !strcmp((const char*)ppc_ptr(c->r[3]), "SFX_SYS_SELECT_NG1") && console::nested_calls() == 1, c->r[3] = c->r[4] = 77, c->budget -= 50, c->preempt |= 1, c->pipe = g_bytes; }
void can_change(Cpu* c) { c->r[3] = g_can && c->pc == g_can_at, c->r[31] = c->f[1].ps0 = 77, c->budget -= 50, c->preempt |= 1; }  // the game's answer; it uses registers

void game_changes(const console::Map& map, const std::map<uint32_t, PpcFunc>& sites) {
    Cpu c = {};
    c.r[13] = kNpcs + 0x7FC0;  // where the program finds its small data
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
    c.r[13] = kNpcs + 0x7FC0;  // where the program finds its small data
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
    mods::set_option("cheat_heal", 1);
    check(r("pouchAddHp", 0, 3, 5) == 999, "any healing fills the HP");
    mods::set_option("cheat_heal", 0), mods::set_option("cheat_hp", 0), mods::set_option("cheat_xp", 1), mods::set_option("hard", 1);
    check(r("pouchAddHp", 0, 3, -3) == (uint32_t)-6 && r("pouchAddHp", 0, 3, 5) == 5 && r("npcHandleHitXp", 0x98, 31, 101) == 51, "the harder game: twice the damage, half the points");
    mods::set_option("hard", 0), mods::set_option("cheat_hp", 1), mods::set_option("cheat_xp", 5);

    const bool sound = !r("hudDisp", 0x140, 3, 0);
    mods::set_option("no_warning", 1), mods::set_option("cheat_light", 1);
    check(sound && r("hudDisp", 0x140, 3, 0) == 1 && r("hudDisp", 0x1EC, 3, 0) == 1 && r("an2_dark", 0xFC, 0, 1) == 9, "no warning at low HP, no darkness");
    mods::set_option("no_warning", 0), mods::set_option("cheat_light", 0);

    mods::set_option("cheat_stylish", 1), mods::set_option("cheat_pit_key", 1);
    check(r("marioStylish", 0x164, 3, -1u) == 8 && r("marioStylish", 0x164, 3, 2) == 2, "a stylish move at every jump on an enemy");
    mods::set_option("other_enemies", 1);
    const auto comes = [&](const char* room, uint32_t number) { strcpy((char*)ppc_ptr(kRoom), room); return r("npcEntryFromSetupEnemy", 0, 5, number); };
    const uint32_t first = comes("he1_01", 2), again = comes("he1_01", 2);
    bool fits = first == again, differs = false;
    for (uint32_t number = 0; number < 433; number++) {
        const uint32_t early = comes("he1_02", number), late = comes("ls1_01", number);
        fits &= early != 302 && early != 11 && (early == number) == (late == number);
        differs |= early != late;
    }
    check(fits && differs && first != 2, "each kind of enemy becomes another one, the same in the whole room, strong ones only in late chapters");
    check(comes("he1_01", 132) == 132 && comes("mac_02", 2) == 2 && comes("dan_01", 2) == 2 && comes("he4_11", 2) == 2, "bosses, the towns, the Pit and the bosses' rooms stay");
    mods::set_option("other_enemies", 0);
    check(comes("he1_01", 2) == 2, "and all is as it was when it is off");

    // items: 65 and 66 have names, the messages are sorted by their keys
    const uint32_t kItems = kNpcs + 0x3000, kMessages = kNpcs + 0x7000, kWords = kMessages + 0x100;
    const char words[] = "in_ice\0<M>Eis\xFC\0in_pc_mario\0Mario\0";
    memcpy(ppc_ptr(kWords), words, sizeof words);
    st32(kMessages + 4, kWords), st32(kMessages + 8, 2), st32(kMessages + 0xC, kMessages + 0x20), st32(kMessages + 0x20, kMessages + 0x30);
    st32(kMessages + 0x30, 0), st32(kMessages + 0x34, 7), st32(kMessages + 0x38, 15), st32(kMessages + 0x3C, 27);
    for (uint32_t i = 65; i <= 215; i++) st32(kItems + 0x2C * i + 0x10, 0);
    st32(kItems + 0x2C * 65 + 0x10, kWords), st32(c.r[13] - 0x7FE8, kMessages), st32(kStory, 2);
    for (uint32_t i = 0; i < 10; i++) st16(kPouch + 0x60 + 2 * i, i < 8 ? 70 : 0);
    const auto room_open = [&](bool open) { st32(kSeq, open ? 2 : 1), st32(kSeq + 4, open ? 2 : 1), scenes::after_field(); };
    room_open(false), run("pouchMain", 0);
    check(mods::items().empty() && !mods::give_item(65), "no items on the title screen");
    room_open(true), run("pouchMain", 0);
    const auto items = mods::items();
    check(items.size() == 1 && items[0].number == 65 && items[0].name == "Eis\u00FC" && !items[0].held, "items have the names of the game");
    const bool taken = mods::give_item(65) && mods::give_item(65) && !mods::give_item(65) && !mods::give_item(216), waits = !ld16(kPouch + 0x70);
    run("pouchMain", 0);
    check(taken && waits && ld16(kPouch + 0x70) == 65 && ld16(kPouch + 0x72) == 65 && mods::items()[0].held == 2 && !mods::give_item(65), "an item comes into the bag while there is room");
    check(item_names::from_japanese("\x83\x7E\x83\x80\x82\xA0\x81\x5B\x90\x46\x82\x52\x82\x6F") == "ミムあー色３Ｐ", "Japanese names");
    int letters = 0, unknown = 0;
    for (int first = 0x88; first <= 0xEA; first++)
        for (int second = 0x40; second <= 0xFC; second++) {
            const int row = 2 * (first - (first < 0xA0 ? 0x81 : 0xC1)) + (second >= 0x9F) + 1;  // 16 to 47 and 48 to 84 are full, but for the ends
            if (second == 0x7F || (first >= 0xA0 && first < 0xE0) || row < 16 || (row == 47 && second > 0x72) || (row == 84 && second > 0xA4)) continue;
            letters++, unknown += item_names::from_japanese(std::string{(char)first, (char)second}) == "?";
        }
    check(letters == 6355 && !unknown && item_names::from_japanese("\x88\x9F\x98\x72\xEA\xA4\x81\x60\xB1\x81\x5C\x85\x40\x81") == "亜腕熙～ｱ―??", "all letters of the Japanese discs " + std::to_string(letters) + ' ' + std::to_string(unknown));

    // sounds as text: a camera that sees x from -10 to 10
    const auto text_for = [](const char* s) { const char* t = captions::text_for(s); return std::string(t ? t : ""); };
    check(text_for("SFX_MAP_STG4_DOOR_OPEN1") == "sound_door_opens" && text_for("SFX_E_HAMMERBROS_ATTACK1") == "sound_attack" && text_for("SFX_P_MARIO_JUMP1").empty() && text_for("SFX_E_NINJA_BOMB_FIRE1") == "sound_explosion"
          && text_for("SFX_EVT_KEY_SEARCH1").empty() && text_for("BGM_MAP_STG1").empty(), "sounds that say something have a text");
    const uint32_t kLens = kNpcs + 0x7400, kPlace = kLens + 0x100, kSound = kLens + 0x120, kLenses = map.at("cameras");
    const uint32_t lens_before = ld32(kLenses + 20);
    for (uint32_t i = 0; i < 0xD4; i += 4) st32(kLens + i, 0);
    const auto put = [](uint32_t at, float v) { st32(at, std::bit_cast<uint32_t>(v)); };
    for (uint32_t i = 0; i < 3; i++) put(kLens + 0x54 + 20 * i, 1);
    put(kLens + 0x94, .1f), put(kLens + 0x94 + 60, 1);
    st32(kLenses + 20, kLens);
    const auto plays = [&](const char* name, float x) {
        strcpy((char*)ppc_ptr(kSound), name), put(kPlace, x), put(kPlace + 4, 0), put(kPlace + 8, 0);
        c.r[3] = kSound, c.r[7] = kPlace, run("__spsndSFXOn", 0);
        return captions::now();
    };
    check(plays("SFX_MAP_OPEN_DOOR1", 8).empty(), "no text unless the player wants it");
    mods::set_option("sound_texts", 1);
    check(plays("SFX_MAP_OPEN_DOOR1", 8).size() == 1 && captions::now()[0].side == 1 && plays("SFX_MAP_OPEN_DOOR1", -8)[0].side == -1 && captions::now().size() == 1, "a sound's text and its side");
    check(plays("SFX_E_PANSY_SING1", 30).size() == 1 && plays("SFX_E_PANSY_SING1", 1).size() == 2 && !captions::now()[1].side, "sounds far away have none");
    mods::set_option("sound_texts", 0), st32(kLenses + 20, lens_before);

    const uint32_t kEnemy = kNpcs + 0x200, kEye = kNpcs + 0x1000;  // a camera that sees everything as it is, 1000 wide
    st32(kNpcs, kNpcs), st32(kNpcs + 4, 1), st32(kNpcs + 8, kEnemy), st32(map.at("cameras") + 4 * 5, kEye);
    for (uint32_t i = 0; i < 0x748; i += 4) st32(kEnemy + i, 0);
    for (uint32_t i = 0; i < 12; i++) st32(kEye + 0x54 + 4 * i, i % 5 ? 0 : 0x3F800000);
    for (uint32_t i = 0; i < 16; i++) st32(kEye + 0x94 + 4 * i, i == 0 || i == 5 ? 0x3B03126F : i == 15 ? 0x3F800000 : 0);
    st32(kEnemy + 8, 1), st32(kEnemy + 0x49C, 39), st32(kEnemy + 0x4EC, 10), st32(kEnemy + 0x4F0, 10);
    const health_bars::Where where{map.at("npcs"), kPlayer, map.at("cameras")};
    const auto corners = [&] {  // after the state: the command that draws, the corners, the end
        const auto& all = health_bars::commands(where);
        const size_t from = all.size() < 67 ? 0 : all.size() - 1 - 16 * 16;
        return from ? std::vector<uint8_t>(all.begin() + (long)from - 2, all.end() - 1) : std::vector<uint8_t>();
    };
    const auto right = [&](const std::vector<uint8_t>& v) { float x; uint32_t w = 0; for (int i = 0; i < 4; i++) w = w << 8 | v[2 + 13 * 16 + i]; memcpy(&x, &w, 4); return x; };
    const auto full = corners();
    st32(kEnemy + 0x4F0, 5);
    const auto hit = corners();
    check(full.size() == 258 && full[1] == 16 && std::fabs(right(full) - .0415f) < 1e-4f && std::fabs(right(hit)) < 1e-4f, "an enemy's bar is as long as its HP");
    st32(kEnemy + 0x4F0, 0);
    const bool none = corners().empty();
    st32(kEnemy + 0x4F0, 1), st32(kEnemy + 0x4EC, 1);
    const bool weak = corners().empty();
    st32(kEnemy + 0x4F0, 99), st32(kEnemy + 0x4EC, 99);
    check(none && weak && corners().empty(), "none for the defeated, for those one hit defeats and for those nothing defeats");
    st32(kEnemy + 0x4F0, 10), st32(kEnemy + 0x4EC, 10), st8(kPlayer + 0x35, 1);
    int pictures = 0;
    while (!corners().empty() && pictures < 100) pictures++;
    st8(kPlayer + 0x35, 0);
    check(pictures == 45 && !corners().empty(), "none in scenes");

    const uint32_t kList = kNpcs + 0x200;
    st32(kNpcs, kNpcs + 0x10), st32(kNpcs + 0x14, 4), st32(kNpcs + 0x18, kList);
    for (uint32_t i = 0; i < 4; i++) st32(kList + 0x748 * i + 8, i == 1 ? 0x40001 : 1), st32(kList + 0x748 * i + 0x4F0, i != 2);
    const auto leaves = [&](uint32_t enemy) { return c.r[3] = kList + 0x748 * enemy, r("npcDropItem", 0, 4, 0x30); };
    memcpy(ppc_ptr(kRoom), "he1_01", 7);
    const bool here = leaves(0) == 0x30;
    memcpy(ppc_ptr(kRoom), "dan_01", 7);
    check(here && !leaves(0) && ld32(kList + 0x748 * 3 + 0x574) == 0x30, "the key of the Pit goes on to a living enemy");
    st32(kList + 0x4F0, 0);
    check(leaves(3) == 0x30, "the last one leaves it");

    const uint32_t kCamera = kNpcs + 0x1E0;
    st32(map.at("cameras") + 4 * 2, kCamera), st32(kPlayer + 0x120, 2), c.r[26] = kPlayer;
    const auto walk = [&](int x, int y, float sx, float sy, uint16_t in_3d) {
        st8(kPlayer + 0x316, (uint8_t)x), st8(kPlayer + 0x317, (uint8_t)y), st16(kCamera + 0xA, in_3d);
        console::g_stick[0] = sx, console::g_stick[1] = sy, run("marioUpdateKeyData", 0x380), console::g_stick[0] = console::g_stick[1] = 0;
        return std::pair((int)(int8_t)ld8(kPlayer + 0x316), (int)(int8_t)ld8(kPlayer + 0x317));
    };
    const bool as_before = walk(127, 0, 0.8f, 0.2f, 1) == std::pair(127, 0);
    mods::set_option("free_walk", 1);
    check(as_before && walk(127, 0, 0.6f, 0.45f, 1) == std::pair(102, 76) && walk(-127, 0, 0.6f, 0.45f, 1) == std::pair(-102, -76), "the player walks where the stick points, with reversed controls the other way");
    check(walk(127, 0, 0.6f, 0.45f, 0) == std::pair(127, 0) && walk(0, 0, 0.6f, 0.45f, 1) == std::pair(0, 0) && walk(127, 127, 0, 0, 1) == std::pair(127, 127), "not in 2D, not when the player can't move, not without the stick");
    mods::set_option("free_walk", 0);

    const uint32_t kHud = kNpcs + 0x1C0;
    mods::set_option("hud_away", 1), mods::set_option("cheat_coins", 0);
    c.r[13] = kHud + 0x7E00, st32(kHud, kHud + 8), st32(kHud + 8, 0), st32(kPouch + 0xC, 9), st32(kPouch + 0x10, 10);
    const auto goes = [&](int steps) { uint32_t n = 0; while (steps--) n += r("hudMain", 0x34, 3, 0); return n; };
    check(!goes(240) && goes(10) == 10, "the HUD goes when nothing changes");
    st32(kPouch + 0x1C, 31);
    check(!goes(240) && goes(1), "and comes with a coin");
    st32(kHud + 8, 0x40000);
    const bool clock_there = !goes(1);
    st32(kHud + 8, 0), st32(kPouch + 0xC, 2);
    check(clock_there && !goes(300), "it stays with the clock of the Pit and at low HP");
    mods::set_option("hud_away", 0);

    const uint32_t kScript = kNpcs + 0x180;
    st32(kScript + 0x14, kScript + 0x20), st32(kScript + 0x20, 0), memset(ppc_ptr(kPouch + 0x60), 0, 20), st16(kPouch + 0x60, 0x50);
    mods::set_option("cheat_keep", 0), mods::set_option("cheat_missed", 1);
    const auto use = [&](uint32_t item, uint32_t first) { r("pausewinUpdate", 0x4F0, 3, item), c.r[3] = kScript, r("itemNoEffect", 0, 4, first); return ld32(kPouch + 0x60); };
    check(use(0x47, 0) == 0x00500000 && use(0x47, 1) == 0x00500047 && !ld16(kPouch + 0x64), "an item without effect goes back into the bag, once");
    st16(kPouch + 0x62, 0), st32(kScript + 0x20, 0x49);
    check(use(0x47, 1) == 0x00500000, "but not one that did something");
    st32(kScript + 0x20, 0), mods::set_option("cheat_keep", 1);
    check(use(0x47, 1) == 0x00500000, "nor one that never left it");

    const uint32_t kSlots = kPouch + 0xB4, kPixlSlots = kPouch + 0xC4;
    memset(ppc_ptr(kSlots), 0, 0x50);
    st32(kSlots, 0x010100D8), st32(kPixlSlots, 0x000000DE), st8(kPouch + 0x10C, 7), st32(kPouch + 0x310, 0);
    const auto room = [](bool open) { st32(kSeq, open ? 2 : 1), st32(kSeq + 4, open ? 2 : 1), scenes::after_field(); };
    st32(kStory, 5), room(false), mods::set_option("give", mods::kCards | mods::kMaps), mods::set_option("give", mods::kStrength | mods::kCharacters | mods::kPixls);
    run("pouchMain", 0);
    check(!ld32(kSlots + 4), "nothing is given on the title screen");
    room(true), run("pouchMain", 0);
    check(!ld32(kSlots + 4), "nor later");
    mods::set_option("give", 31), mods::state_loaded(), run("pouchMain", 0);
    check(!ld32(kSlots + 4), "nor in a state that was loaded since");
    mods::set_option("give", mods::kCards | mods::kMaps), mods::set_option("give", mods::kStrength | mods::kCharacters | mods::kPixls), run("pouchMain", 0);
    check(ld32(kSlots) == 0x010100D8 && ld32(kSlots + 4) == 0x010000D9 && ld32(kSlots + 12) == 0x010000DB, "the characters are there, Mario stays in use");
    check(ld32(kPixlSlots) == 0x010000DE && ld32(kPixlSlots + 4) == 0x010000DD && ld32(kPixlSlots + 40) == 0x010000E7 && !ld32(kPixlSlots + 44), "each Pixl once");
    check(ld8(kPouch + 0x10C) == 7 && ld8(kPouch + 0x20B) == 1 && ld32(kPouch + 0x344) == 0xFFFFFFFF && ld32(kPouch + 0x310) == 0xFFFF, "all cards and maps");
    check(ld32(kPouch + 8) == 99 && ld32(kPouch + 0xC) == 999 && ld32(kPouch + 0x10) == 999, "attack and HP");
    st32(kPouch + 8, 1), run("pouchMain", 0);
    check(ld32(kPouch + 8) == 1, "only once");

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

    mods::set_option("other_enemies", 1), strcpy((char*)ppc_ptr(kRoom), "he1_01");
    std::set<uint32_t> kinds;
    for (int visit = 0; visit < 20; visit++) {
        const auto comes = [&] { return c.r[5] = 2, run("npcEntryFromSetupEnemy", 0), c.r[5]; };
        const uint32_t first = comes();
        check(first != 2 && comes() == first, "other enemies of one kind each");
        kinds.insert(first);
        st32(kSeq, 3), scenes::after_field(), room(true);
    }
    check(kinds.size() > 1, "others when the same room is entered again");
    mods::set_option("other_enemies", 0);

    const auto step = [&] { return c.r[3] = 0, run("pausewinUpdate", 0x250), c.r[3] && mods::switching(); };
    const uint32_t kMenu = kText2;
    const auto opened = [&] { return c.r[3] = kMenu, c.r[4] = 0xA, run("pausewinUpdate", 0x2A8), c.r[4]; };
    st32(kPlayer + 4, 0), st8(kPlayer + 0x38, 0);
    check(!step() && opened() == 0xA, "the quick menu is the game's own");
    mods::set_option("switch", mods::kNextCharacter);
    check(step() && opened() == 0x14 && ld32(kMenu + 0x2C) == 217 && !step(), "the next character comes without the quick menu");
    mods::set_option("switch", mods::kNextPixl);
    check(step() && opened() == 0x1E && ld32(kMenu + 0x2C) >= 221 && ld8(kPixlSlots + 1) + ld8(kPixlSlots + 5) == 1, "the next Pixl, too");
    mods::set_option("switch", mods::kNextCharacter);
    const bool asked = step();
    run("pouchMain", 0);
    check(asked && !mods::switching(), "the game may refuse it");
    mods::set_option("switch", 224), g_can = false;
    int waited = 0;
    while (!step() && waited < 30) run("pouchMain", 0), waited++;
    g_can = true;
    check(waited == 30 && !step(), "a wish that can't come true ends");
    mods::set_option("switch", mods::kNextCharacter);
    for (int i = 0; i < 16; i++) run("pouchMain", 0);  // a scene, where the game does not ask
    check(!step(), "also while the game does not look for it");
    check(!g_heard, "without a sound");

    const uint32_t kBag = kPouch + 0x60, kWay = kDoors + 0x20;
    const auto uses = [&](int item) { return mods::set_option("switch", item | mods::kAloud), step() ? opened() : 0; };
    const auto refused = [&] { return run("pouchMain", 0), run("pouchMain", 0), std::exchange(g_heard, 0) == 1; };
    for (int i = 0; i < 10; i++) st16(kBag + 2 * i, 0);
    st16(kBag, 0x41), st16(kBag + 6, 0x47), st32(kDoors, kWay), st16(kWay, 0), st32(kPlayer, 0);
    check(uses(0x41) == 0x28 && ld32(kMenu + 0x2C) == 0x41 && !refused(), "an item of the bag comes into use");
    check(!uses(0x42) && refused(), "one that is not in the bag is refused with the game's sound");
    st32(kPlayer, 0x02000000);
    check(!uses(0x41) && refused(), "so is every one while the player walks in the background");
    st32(kPlayer, 0), st16(kWay, 0x400);
    check(!uses(0x47) && refused() && uses(0x41) == 0x28, "and some on the way there, as in the quick menu");
    st16(kWay, 0);
    mods::set_option("switch", 0x41 | mods::kAloud);
    for (int i = 0; i < 16; i++) run("pouchMain", 0);
    check(refused(), "a wish that the game never took is heard, too");
    mods::set_option("refused", 1);
    check(refused() && !refused(), "the sound alone");

    const auto keeps = [&](auto&& what) {  // what belongs to the host goes on, the rest is as it was
        c.budget = 1000, c.preempt = 0, c.pipe = 0;
        for (int i = 14; i < 32; i++) c.r[i] = i, c.f[i].ps0 = i;
        what();
        bool same = true;
        for (int i = 14; i < 32; i++) same &= c.r[i] == (uint32_t)i && c.f[i].ps0 == i;
        return same && c.budget == 950 && c.preempt == 1;
    };
    mods::set_option("refused", 1), g_bytes = 4;
    check(keeps([&] { run("pouchMain", 0); }) && std::exchange(c.pipe, 0) == 4 && std::exchange(g_heard, 0) == 1, "the clock and a thread that waits go on after the sound");
    g_bytes = 0;
    mods::set_option("switch", mods::kNextPixl);
    check(keeps([&] { run("pausewinUpdate", 0x250); }) && mods::switching(), "and after the question whether the Pixl can change");
    run("pouchMain", 0), c.preempt = 0;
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

    mods::set_option("talk_on", 1);
    remote.buttons = 0, step(10);
    check(!step(100), "a page waits while nothing is held");
    remote.buttons = input::kTwo;
    check(!step(20) && step(80) >= 2, "speech goes on while the button is held");
    remote.buttons = 0, step();
    remote.buttons = input::kTwo;
    int typed = 0;
    for (int i = 0; i < 80; i++) given = scenes::read(remote), console::machine.remote.held = given.buttons, scenes::after_field(), typed += pressed("msgMain", 0x390) != 0;
    check(!typed, "but writes as fast as before");
    answered = false;
    for (int i = 0; i < 80; i++) ask(0), answered |= step(1) != 0;
    check(!answered, "and stops at a question");
    mods::set_option("talk_on", 0);
    check(!step(80), "off, it waits for a new press");
    remote.buttons = 0, step(10);
}

void level_map(const console::Map& map, const std::map<uint32_t, PpcFunc>& sites) {
    Cpu c = {};
    c.r[13] = kNpcs + 0x7FC0;
    const auto run = [&](const char* function, uint32_t offset, uint32_t r3) { return c.r[3] = r3, c.pc = 1, sites.at(at(map, function, offset))(&c), c.r[3]; };
    const auto heard_now = [] { return std::exchange(g_last_sound, ""); };
    input::Remote hands;
    hands.buttons = input::kTwo | input::kRight;
    constexpr uint32_t kPage = kNpcs + 0xB00;
    st32(c.r[13] - 0x75D0, kPage), st32(kPage + 0x1C, 1);
    enum { Closed, Ours, Page } step = Closed;
    bool allowed = true;
    const auto game = [&](uint32_t pressed = 0) {
        const input::Remote got = map_hold::read(hands);
        if (step == Closed && run("pausewinUpdate", 0xF4, pressed) & 0x1000 && allowed) run("pausewinUpdate", 0x178, 0), step = c.pc ? Page : Ours;
        else if (step == Ours && !run("pausewinUpdate", 0x65C, 9)) step = Closed;
        run("pouchMain", 0, 0);
        return got.buttons;
    };
    heard_now();
    mods::set_option("level_map", 0), map_hold::open();
    check(game() == hands.buttons && step == Closed && !map_hold::is_open(), "a map that is switched off does not stop the game");
    check(game(0x1000) == hands.buttons && step == Page, "the game's own button opens its own menu");
    step = Closed, mods::set_option("level_map", 1);
    check(game() == hands.buttons && !map_hold::is_open() && heard_now().empty(), "nothing opens without a wish");
    map_hold::open();
    game();
    check(step == Ours && map_hold::is_open() && heard_now() == "SFX_SYS_MENU_OPEN1", "the map opens by the rules and with the sound of the game's menu");
    check(ld32(kPage + 0x1C) == 0x3C, "the game's page is in the step in which it waits for its end");
    bool still = true;
    for (int i = 0; i < 100; i++) still &= !game() && step == Ours;
    check(still, "the game waits and hears none of the buttons");
    map_hold::close();
    game();
    check(step == Closed && !map_hold::holds() && heard_now() == "SFX_SYS_MENU_CLOSE1", "it goes on when the map is closed");
    check(!game(), "what was held at the end was not pressed in the game");
    hands.buttons = input::kRight | input::kOne;
    check(game() == input::kOne, "but what is pressed after it was");
    hands.buttons = 0, game(), hands.buttons = input::kRight;
    check(game() == input::kRight, "also the same button again");

    allowed = false, map_hold::open();
    for (int i = 0; i < 50; i++) game();
    check(!map_hold::is_open(), "where the game allows no menu there is no map");
    allowed = true, game();
    check(map_hold::is_open() && heard_now() == "SFX_SYS_MENU_OPEN1", "a wish waits a second for the player to land");
    map_hold::close(), game(), heard_now();
    allowed = false, map_hold::open();
    for (int i = 0; i < 70; i++) game();
    allowed = true, game();
    check(!map_hold::is_open() && heard_now() == "SFX_SYS_SELECT_NG1", "then it ends with the sound for what is not possible");
    map_hold::open(), game(0x1000);
    check(step == Page && !map_hold::is_open(), "the game's button pressed in the same moment wins");
    step = Closed, game();
    check(step == Closed, "and the wish is gone");

    map_hold::open(), game(), heard_now();
    map_hold::game_menu(), game();
    check(step == Closed && !map_hold::holds() && heard_now() == "SFX_SYS_MENU_CLOSE1", "on the way to the game's own menu the map closes");
    game();
    check(step == Page && !map_hold::holds(), "then that menu opens");
    step = Closed;
    for (int i = 0; i < 40; i++) game();
    check(step == Closed && heard_now().empty(), "once");

    map_hold::open(), game();
    mods::state_loaded(), step = Ours, heard_now();
    check(!map_hold::holds(), "a loaded state ends the map");
    c.r[3] = 5, c.pc = 1, sites.at(at(map, "pausewinUpdate", 0x65C))(&c);
    check(c.r[3] == 0 && c.pc == 0 && heard_now().empty(), "one that was made with the map open goes on by itself");
    step = Closed, map_hold::open(), game();
    for (int i = 0; i < 40; i++) map_hold::read(hands);
    check(!map_hold::holds(), "the map ends when the game does not ask for it any more");
    map_hold::open(), game(), mods::set_option("level_map", 0), game();
    check(step == Closed && !map_hold::holds(), "and when it is switched off");
}

}  // namespace

void mods_tests() {
    console::Map map = {{"pouch", kPouch}, {"story", kStory}, {"npcs", kNpcs}, {"mapName", kRoom}, {"player", kPlayer}, {"cameras", 0x80605F00}, {"itemDataTable", kNpcs + 0x3000}, {"nowSeq", kSeq}, {"nextMap", kSeq + 0x10}, {"titleName", kSeq + 0x20}};
    for (const mods::Place& k : mods::kPlaces) map.insert({k.function, kCode + kEach * (uint32_t)map.size()});
    map["evtDoorWp"] = kDoors;
    for (const char* name : {"msgSearch", "pixlCanChange", "__spsndSFXOn"}) map.insert({name, kCode + kEach * (uint32_t)map.size()});
    const auto program = [&](uint32_t wrong, bool other = false) {
        recomp::Section text{kCode, true, std::vector<uint8_t>(kEach * (map.size() + 1))};
        for (const mods::Place& k : mods::kPlaces) {
            const uint32_t a = at(map, k.function, other && k.other ? k.other : k.offset), code = a == wrong ? 0 : k.code;
            for (int i = 0; i < 4; i++) text.bytes[a - kCode + i] = (uint8_t)(code >> (24 - 8 * i));
        }
        const uint32_t hud = at(map, "hudMain", 0x7C) - kCode;  // where the program takes its data from
        text.bytes[hud] = 0x80, text.bytes[hud + 1] = 0x8D, text.bytes[hud + 2] = 0x82;
        const uint32_t search = at(map, "msgSearch", 0x18) - kCode;
        text.bytes[search] = 0x83, text.bytes[search + 1] = 0xED, text.bytes[search + 2] = 0x80, text.bytes[search + 3] = 0x18;
        uint32_t page = at(map, "pausewinUpdate", 0x17C) - kCode;  // its step becomes 0x3C, then the end of the function
        for (const uint32_t code : {0x806D8A30u, 0x3800003Cu, 0x9003001Cu, 0x480004F4u})
            for (int i = 0; i < 4; i++) text.bytes[page++] = (uint8_t)(code >> (24 - 8 * i));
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
    g_can_at = at(map, "pixlCanChange", 0), g_sound_at = at(map, "__spsndSFXOn", 0);
    g_ppc_text_table[(at(map, "pixlCanChange", 0) - guestmap::kTextBase) / 4] = can_change;
    g_ppc_text_table[(at(map, "__spsndSFXOn", 0) - guestmap::kTextBase) / 4] = heard;
    game_changes(map, sites);
    cheats(map, sites);
    hands(map, sites);
    recomp::Program ours = program(0);
    recomp::CodePatch menu;
    menu.writes.push_back({at(map, "pausewinUpdate", 0x178), {0x48, 0, 0, 0x28}});
    ours.change(menu);
    check(mods::find_sites(ours, map, found, err), "the places are found with the menu on another button " + err);
    std::set<std::pair<uint32_t, uint32_t>> jumps;
    for (const recomp::Site& s : found) if (s.to) jumps.insert({s.address, s.to});
    check(jumps == std::set<std::pair<uint32_t, uint32_t>>{{at(map, "pausewinUpdate", 0x178), at(map, "pausewinUpdate", 0x67C)}, {at(map, "pausewinUpdate", 0x65C), at(map, "pausewinUpdate", 0x660)}}, "the map skips only the two calls of the game's page");
    level_map(map, sites);
    for (const char* name : {"cheats", "intro_skip", "instant_text", "one_is_no"}) mods::set_option(name, 0);
    mods::set_option("skip_fade", 1);
}
