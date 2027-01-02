// SPDX-License-Identifier: MPL-2.0
#include "mods.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <mutex>
#include <span>
#include <string_view>
#include <utility>

#include "../guest_map.h"
#include "../gx/parser.h"
#include "../hardware.h"
#include "../runtime.h"
#include "aside.h"
#include "captions.h"
#include "clock.h"
#include "health_bars.h"
#include "item_names.h"
#include "machine.h"
#include "map_hold.h"
#include "rate.h"
#include "scenes.h"

namespace mods {

namespace {

std::atomic<int> skip_fade{1}, intro_skip{0}, instant_text{0}, one_is_no{0};
std::atomic<int> cheats{0}, hp{0}, hits{0}, flip{0}, strike{0}, keep{0}, coins{0}, pickup{1}, xp{1}, shop{0}, speed{100}, moon{0}, status{0}, clock{0}, tokens{0}, heal{0}, hard{0}, quiet{0}, light{0}, stylish{0}, pit_key{0}, missed{0}, hud_away{0}, free_walk{0}, other_enemies{0}, bars{0}, sound_texts{0}, scene_end{1};
std::atomic<uint32_t> gifts{0}, wish{0};
std::atomic<float> wide{1}, tall{1};

const struct { const char* name; std::atomic<int>* value; } kOptions[] = {
    {"skip_fade", &skip_fade}, {"intro_skip", &intro_skip}, {"instant_text", &instant_text}, {"one_is_no", &one_is_no},
    {"cheats", &cheats}, {"cheat_hp", &hp}, {"cheat_hits", &hits}, {"cheat_flip", &flip}, {"cheat_strike", &strike}, {"cheat_keep", &keep},
    {"cheat_coins", &coins}, {"cheat_pickup", &pickup}, {"cheat_xp", &xp}, {"cheat_shop", &shop}, {"cheat_speed", &speed}, {"cheat_moon", &moon},
    {"cheat_status", &status}, {"cheat_clock", &clock}, {"cheat_tokens", &tokens},
    {"cheat_heal", &heal}, {"hard", &hard}, {"no_warning", &quiet}, {"cheat_light", &light}, {"cheat_stylish", &stylish}, {"cheat_pit_key", &pit_key}, {"cheat_missed", &missed}, {"hud_away", &hud_away}, {"free_walk", &free_walk}, {"other_enemies", &other_enemies}, {"health_bars", &bars}, {"sound_texts", &sound_texts}, {"scene_end", &scene_end}};

uint32_t g_pouch, g_story, g_npcs, g_room, g_player, g_cameras, g_items, g_message_place, g_can_change, g_sound, g_doors;  // where the program has them
constexpr uint32_t kMostCoins = 999, kMostHp = 999, kMostAttack = 99;

bool on(const std::atomic<int>& option) { return option.load(std::memory_order_relaxed) != 0; }
bool cheat(const std::atomic<int>& option) { return on(cheats) && on(option); }
int times(const std::atomic<int>& option, int normal) { return on(cheats) ? option.load(std::memory_order_relaxed) : normal; }

// ---- the screens before the game: health and safety, "hold the Wii Remote sideways"

// Step 0 fades the first one in: now it makes the picture black at once, with the fade of step 8.
void first_fade(Cpu* c) {
    if (on(skip_fade)) c->r[3] = 18, c->r[4] = 1;
}
// Step 2 lets the game load its common files and shows the screen until a button is pressed, which counts after 1250 ms.
void button_time(Cpu* c) {
    if (on(skip_fade)) c->r[6] = 0;
}
void button_pressed(Cpu* c) {  // the branch for none is not taken
    if (on(skip_fade)) c->cr[2] = 0;
}
// It goes on to step 9, which waits until the files are there and then looks for the save file.
void next_screen(Cpu* c) {
    if (on(skip_fade)) c->r[3] += 6;
}

// ---- a new game

// seqSetSeq(3, "aa1_01", "pro_1_1"): the story's beginning up to Flipside. Its scenes leave nothing behind but the number
// of the story's step, 2, with which Flipside's first scene starts.
void new_game(Cpu* c) {
    if (!on(intro_skip)) return;
    memcpy(ppc_ptr(guestmap::kModBase), "mac_02", 7);
    c->r[4] = guestmap::kModBase, c->r[5] = 0;
    st32(g_story, 2);
}

// ---- speech bubbles

// As if the player held the button that writes a page at once (4), except where the text does not allow it (0x80).
void write_page(Cpu* c) {
    if (on(instant_text) && !(c->r[3] & 0x80)) c->r[3] |= 4;
}

// ---- questions

// "<select FIRST CANCEL WIDTH HEIGHT>" and the answers, a line each: what button 1 chooses is CANCEL, and with -1 it does
// nothing. That is so in most questions of the game, also where the answers are Yes and No, in the words of its languages:
constexpr std::string_view kYesNo[] = {"Yes\nNo", "Oui\nNon", "Ja\nNein", "S\xEC\nNo", "S\xED\nNo", "\x82\xCD\x81\x40\x82\xA2\n\x82\xA2\x82\xA2\x82\xA6",
                                        "\xEC\x98\x88\n\xEC\x95\x84\xEB\x8B\x88\xEC\x9A\x94"};
// The game reads a question: r0 is CANCEL. TEXT is what follows the ">".
void no_button(Cpu* c, uint32_t text) {
    if (!on(one_is_no) || c->r[0] != 0xFFFFFFFF) return;
    std::string_view answers((const char*)ppc_ptr(text), 64);
    answers = answers.substr(0, answers.find('\0'));
    if (answers.starts_with('\n') && std::ranges::find(kYesNo, answers.substr(1)) != std::end(kYesNo)) c->r[0] = 1;
}
void question(Cpu* c) { no_button(c, c->r[15]); }
void korean_question(Cpu* c) { no_button(c, ld32(c->r[1] + 0x70)); }

// ---- cheats

void add_hp(Cpu* c) {
    const auto more = (int32_t)c->r[3];
    if (more < 0) c->r[3] = cheat(hp) ? 0 : on(hard) ? 2 * more : more;
    if (more > 0 && cheat(heal)) c->r[3] = kMostHp;  // the game stops at the player's own most
}
void can_be_hurt(Cpu* c) {  // the answer, at the end
    if (cheat(hits)) c->r[3] = 0;
}
// "Has the player the card that stops the flip gauge?" Then the game fills it and lets it stand.
void flip_card(Cpu* c) {
    if (cheat(flip)) c->r[3] = 1;
}

// Bosses and what belongs to them, and characters whose scenes count on a fight of some length.
bool fights_on(uint32_t tribe) {
    return (tribe >= 262 && tribe <= 264)      // Underhands
           || tribe == 203 || tribe == 204      // Cragnons under a spell, who cost points
           || (tribe >= 270 && tribe <= 337)   // from O'Chunks to the shadow heroes, with their blocks, hands, missiles and shots
           || tribe == 437                     // King Sammer
           || (tribe >= 453 && tribe <= 461)   // the figures of the arcade's games
           || (tribe >= 499 && tribe <= 501)   // the heads of the Underchomp
           || (tribe >= 511 && tribe <= 514);  // Brobot L-type's hands and feet
}
void enemy_hp(Cpu* c) {  // r23 is the damage, r24 the enemy, r0 what it has left
    if (cheat(strike) && (int32_t)c->r[23] > 0 && (int32_t)c->r[0] > 0 && !fights_on(ld32(c->r[24] + 0x49C))) c->r[0] = 0;
}

uint32_t g_used = 0;  // the item that was taken out of the bag last
void used_item(Cpu* c) {  // the branch around taking it out of the bag, for things that are not items
    if (cheat(keep)) c->cr[0] = 1;
    g_used = cheat(keep) || c->r[3] < 0x41 || c->r[3] >= 0xD8 ? 0 : c->r[3];
}
// The message of an item's script r3 comes (r4: for the first time). Message 0, "no effect": the item goes back into the bag.
void no_effect(Cpu* c) {
    if (!c->r[4] || !g_used || ld32(ld32(c->r[3] + 0x14))) return;
    const uint32_t item = std::exchange(g_used, 0);
    for (uint32_t slot = g_pouch + 0x60; cheat(missed) && slot < g_pouch + 0x74; slot += 2)
        if (!ld16(slot)) return st16(slot, item);
}
// Into the first free slot of `count`, as the game's pouchAddItem does it, but the one in use stays.
void unlock(uint32_t slots, int count, uint32_t item) {
    uint32_t free = 0;
    for (int i = count - 1; i >= 0; i--) {
        const uint32_t slot = slots + 4 * i, has = ld16(slot + 2);
        if (has == item) return st8(slot, 1);
        if (!has) free = slot;
    }
    if (free) st8(free, 1), st8(free + 1, 0), st16(free + 2, item);
}
void give(uint32_t what) {
    if (what & kCards)
        for (uint32_t i = 0; i < 256; i++) {
            const uint32_t card = g_pouch + 0x10C + i, known = g_pouch + 0x328 + i / 32 * 4;
            if (!ld8(card)) st8(card, 1);
            st32(known, ld32(known) | 1u << i % 32);
        }
    if (what & kMaps) st32(g_pouch + 0x30C, 0xFFFFFFFF), st32(g_pouch + 0x310, ld32(g_pouch + 0x310) | 0xFFFF);
    if (what & kStrength) st32(g_pouch + 0x8, kMostAttack), st32(g_pouch + 0xC, kMostHp), st32(g_pouch + 0x10, kMostHp);
    if (what & kCharacters)
        for (uint32_t item = 216; item <= 219; item++) unlock(g_pouch + 0xB4, 4, item);
    if (what & kPixls)
        for (uint32_t item = 221; item <= 231; item++) unlock(g_pouch + 0xC4, 16, item);  // 220 is Tippi, who is none of them
}

// ---- items from the list in the menu

constexpr uint32_t kFirstItem = 65, kLastItem = 215, kItems = 538, kItemSize = 0x2C, kBag = 0x60, kBagPlaces = 10;
std::atomic<uint32_t> g_messages{0};  // where the game keeps its messages, once it runs
std::mutex g_waiting_mutex;
std::vector<uint32_t> g_waiting;      // to come into the bag
std::atomic<bool> g_any_waiting{false};

void fill_bag(Cpu* c) {
    g_messages = ld32(c->r[13] + (int32_t)(int16_t)g_message_place);
    if (!g_any_waiting.load(std::memory_order_relaxed)) return;
    const std::lock_guard<std::mutex> lock(g_waiting_mutex);
    for (uint32_t slot = g_pouch + kBag; slot < g_pouch + kBag + 2 * kBagPlaces && !g_waiting.empty(); slot += 2)
        if (!ld16(slot)) st16(slot, g_waiting.front()), g_waiting.erase(g_waiting.begin());
    g_waiting.clear(), g_any_waiting = false;
}

uint32_t g_coins = 0;  // at the end of the step before
// A room is open: what is given stays in the player's game. On the title screen the last one's is still there, too.
bool in_game() { return scenes::state() & scenes::kInRoom; }

void forget_gifts() {
    gifts = 0;
    const std::lock_guard<std::mutex> lock(g_waiting_mutex);
    g_waiting.clear(), g_any_waiting = false;
}

uint32_t g_next = 0;  // the character, Pixl or item that shall come now, during one call of pausewinUpdate
constexpr int kPatience = 15;  // steps
std::atomic<bool> g_refused{false};  // the player shall hear it

// A function of the game that the running one does not know of: it gets its registers back. What belongs to the host goes on: the clock, a thread
// or a save state that waits, the bytes for the graphics chip.
uint32_t aside(Cpu* c, uint32_t address, const std::array<uint32_t, 6>& arguments = {}) {
    hardware::flush_pipe(c);
    const Cpu before = *c;
    std::ranges::copy(arguments, c->r + 3);
    console::call_game(c, address);
    const uint32_t answer = c->r[3], preempt = c->preempt, pipe = c->pipe;
    const int32_t budget = c->budget;
    *c = before;
    c->budget = budget, c->preempt = preempt, c->pipe = pipe;
    return answer;
}
// The game's sound for a choice that is not possible
void sound(Cpu* c, std::string_view name) {
    constexpr uint32_t kName = guestmap::kModBase + 0x20;
    memcpy(ppc_ptr(kName), name.data(), name.size()), st8(kName + (uint32_t)name.size(), 0);
    aside(c, g_sound, {kName, ~0u, ~0u});
}
void refusal(Cpu* c) { sound(c, "SFX_SYS_SELECT_NG1"); }
std::atomic<int> g_waited{0};  // how long the wish for another character is there

void every_step(Cpu* c) {  // after the game's scripts, before the number of coins on the screen moves
    g_next = 0;
    if (wish && ++g_waited > kPatience) g_refused = g_refused || wish & kAloud, wish = 0;
    const bool map_refused = map_hold::take_refused();
    if (g_refused.exchange(false) || map_refused) refusal(c);
    if (!in_game() && (gifts || g_any_waiting)) forget_gifts();
    fill_bag(c);
    if (cheat(coins)) st32(g_pouch + 0x1C, kMostCoins);
    g_coins = ld32(g_pouch + 0x1C);
    if (cheat(tokens)) st32(g_pouch + 0x688, 9999);
    if (gifts.load(std::memory_order_relaxed)) give(gifts.exchange(0));
}
void picked_coins(Cpu* c) { c->r[3] *= times(pickup, 1); }
void enemy_points(Cpu* c) {
    if ((int32_t)c->r[31] <= 0) return;
    c->r[31] *= times(xp, 1);
    if (on(hard)) c->r[31] = (c->r[31] + 1) / 2;
}
void price(Cpu* c) {  // of what a shop sells: for its list, for the question and for paying
    if (cheat(shop)) c->r[5] = 0;
}
// After each payment the script waits for the sound of coins being counted, except when the player has 999 (r3). It never
// comes if nothing was paid or every_step gives the coins back.
void paid(Cpu* c) {
    if (cheat(coins) || (cheat(shop) && c->r[3] == g_coins)) c->r[3] = kMostCoins;
}
void speed_factor(Cpu* c) {
    if (const int percent = times(speed, 100); percent != 100) c->f[31].ps0 = (float)(c->f[31].ps0 * percent / 100);
}

// A jump is a curve over its time. As soon as the player rises more slowly than kRise, time stands still while the button
// is held, and the player goes on at that speed. Then the curve ends as the game's own.
constexpr float kRise = 3;  // in a sixtieth of a second
float g_rise = 0;           // of this step; 0: the game's
void jump_time(Cpu* c) {    // r31 is the player, f1 the length of the step in sixtieths
    const uint32_t player = c->r[31];
    const bool held = ld16(player + 0x30C) & 0x100, started = ldf32(player + 0xCD8) > 0;
    const float rise = kRise * (float)c->f[1].ps0;
    g_rise = cheat(moon) && held && started && ldf32(player + 0xCE0) <= rise ? rise : 0;
    if (g_rise) c->f[1].ps0 = 0;
}
void jump_height(Cpu* c) {
    if (g_rise) c->f[0].ps0 = g_rise;
}

void new_status(Cpu* c) {  // poison, slow, no skills, no jump, reversed controls; 0x10000: the last four at once
    if (cheat(status)) c->r[3] &= ~0x1001Fu;
}
void clock_second(Cpu* c) {  // the branch for "not yet"
    if (cheat(clock)) c->cr[2] = 1;
}

void warning(Cpu* c) {  // "Is its sound still playing?" Then the game starts no other.
    if (on(quiet)) c->r[3] = 1;
}
// The game keeps the direction of the directional pad as that of a stick: -127 to 127 to the right and down, both turned round
// while the player's controls are reversed. In 3D it walks in any direction it finds there, so it gets that of the real one.
void direction(Cpu* c) {
    const uint32_t player = c->r[26];
    const float x = (int8_t)ld8(player + 0x316), y = (int8_t)ld8(player + 0x317);
    const float sx = console::g_stick[0], sy = console::g_stick[1], length = std::sqrt(sx * sx + sy * sy);
    if (!on(free_walk) || (x == 0 && y == 0) || length == 0 || !ld16(ld32(g_cameras + 4 * ld32(player + 0x120)) + 0xA)) return;
    const float to = (x * sx + y * sy < 0 ? -127 : 127) / length;
    st8(player + 0x316, (uint8_t)(int8_t)std::lround(sx * to)), st8(player + 0x317, (uint8_t)(int8_t)std::lround(sy * to));
}

// "Must the HUD go?" It slides out, as the game does it in scenes, when for 4 seconds nothing in it has changed. It stays
// at low HP, while the flip gauge moves and with the clock of the Pit (0x40000 in its flags).
int16_t g_hud = 0;  // where its data is, from r13
void hud_step(Cpu* c) {
    static uint32_t seen[7];
    static int rest = 0;
    uint32_t now[7];
    for (int i = 0; i < 7; i++) now[i] = ld32(g_pouch + 4 + 4 * i);  // level, attack, HP, highest HP, flip gauge, points, coins
    rest = memcmp(seen, now, sizeof now) ? 0 : std::min(rest + 1, 240);
    memcpy(seen, now, sizeof now);
    if (on(hud_away) && rest == 240 && 4 * now[2] > now[3] && !(ld32(ld32(c->r[13] + g_hud)) & 0x40000)) c->r[3] = 1;
}
void darkness(Cpu* c) {  // of four rooms in 7-2: with this bit of the game's state it is not drawn
    if (cheat(light)) c->r[0] |= 8;
}

// "How was the Wii Remote shaken?" (0 to 9; more: not at all), once after a jump on an enemy. 8 is the best move.
void shaken(Cpu* c) {
    if (cheat(stylish) && c->r[3] > 9) c->r[3] = 8;
}
// Other enemies: a room of chapters 1 to 8 brings in one of its enemies, of the kind r5. Each kind there becomes another one that
// walks or flies like it, chosen anew when the player enters the room, and not much stronger than the chapter allows (highest HP).
// Which kinds and rooms can be changed without harm comes from Skawo's Super Paper Mario Level Editor/Randomizer (MIT licence).
struct Kind { uint16_t number; uint8_t hp; };
constexpr Kind kWalkers[] = {{2, 1}, {3, 1}, {8, 1}, {9, 1}, {11, 15}, {19, 20}, {20, 5}, {24, 4}, {36, 10}, {38, 15}, {39, 10}, {40, 10}, {53, 1}, {56, 1},
                             {59, 4}, {75, 6}, {77, 2}, {78, 5}, {96, 3}, {126, 6}, {127, 12}, {144, 4}, {148, 4}, {194, 10}, {195, 10}, {217, 10},
                             {221, 10}, {222, 10}, {235, 2}, {237, 1}, {239, 12}, {243, 12}, {245, 12}, {250, 2}, {251, 10}, {289, 8}, {291, 12},
                             {302, 30}, {409, 5}, {411, 5}, {413, 5}};
constexpr Kind kFliers[] = {{4, 1}, {14, 1}, {15, 1}, {21, 5}, {57, 1}, {58, 1}, {111, 13}, {154, 5}, {159, 15}, {238, 1}, {278, 10}};
constexpr struct { const char* rooms; uint8_t hp; } kChapters[] = {{"he", 2}, {"mi", 5}, {"ta", 5}, {"sp", 6}, {"gn", 10}, {"wa", 10}, {"an", 12}, {"ls", 30}};
constexpr const char* kNoOthers[] = {"he4_11", "gn4_13", "gn4_16", "ls2_10", "ls2_11", "ls2_12", "ls4_11", "mi1_02", "mi1_03", "mi1_05", "mi1_07", "mi2_03",
                                     "mi2_09", "mi2_10", "mi2_11", "mi4_14", "sp4_13", "sp4_17", "ta1_02", "ta2_05", "ta4_13"};  // bosses and tasks

uint32_t other_kind(std::span<const Kind> kinds, uint32_t number, uint32_t hp, uint32_t chance) {
    const auto old = std::find_if(kinds.begin(), kinds.end(), [&](const Kind& k) { return k.number == number; });
    if (old == kinds.end()) return number;
    uint32_t fitting[std::size(kWalkers)], count = 0;
    for (const Kind& k : kinds) if (&k != &*old && k.hp <= std::max<uint32_t>(hp, old->hp)) fitting[count++] = k.number;
    return fitting[chance % count];
}
void enemy_comes(Cpu* c) {
    static uint32_t visits = ~0u, visit = 0;
    if (!on(other_enemies)) return;
    if (visits != scenes::rooms_entered()) visits = scenes::rooms_entered(), visit = (uint32_t)console::now(c) + visits * 0x9E3779B1u;
    const char* now = (const char*)ppc_ptr(g_room);
    for (const char* none : kNoOthers) if (!strcmp(now, none)) return;
    for (const auto& chapter : kChapters) {
        if (strncmp(now, chapter.rooms, 2) || !isdigit((unsigned char)now[2])) continue;
        const uint32_t number = c->r[5], chance = (visit ^ number * 0x9E3779B1u) * 0x85EBCA6Bu >> 12;
        c->r[5] = other_kind(kFliers, other_kind(kWalkers, number, chapter.hp, chance), chapter.hp, chance);
        return;
    }
}

// The game draws what camera r3 sees: before the HUD, over the level.
constexpr uint32_t kCamera2d = 11;
void before_camera(Cpu* c) {
    if (c->r[3] != kCamera2d) return;
    if (on(scene_end)) {
        const uint8_t mark = gx::kSceneDrawn;
        hardware::flush_pipe(c);
        hardware::pipe().write(&mark, 1);
    }
    if (!on(bars)) return;
    const auto& commands = health_bars::commands({g_npcs, g_player, g_cameras});
    if (commands.empty()) return;
    hardware::flush_pipe(c);
    hardware::pipe().write(commands.data(), commands.size());
}

// Is one of eight corners of a part of the room in the picture, which reaches from -1 to 1? If not, it is not drawn.
void corners_seen(Cpu* c) {
    const float x = wide.load(std::memory_order_relaxed), y = tall.load(std::memory_order_relaxed);
    if (x == 1 && y == 1) return;
    for (uint32_t at = c->r[1] + 0xF8, end = at + 8 * 12; at < end; at += 12)
        st32(at, std::bit_cast<uint32_t>(std::bit_cast<float>(ld32(at)) / x)), st32(at + 4, std::bit_cast<uint32_t>(std::bit_cast<float>(ld32(at + 4)) / y));
}

// The enemy r3 is defeated and leaves item r4. In the Pit, one of a floor's enemies has the key: it hands it on to another
// one, as evt_dan_decide_key_enemy counts them, until it is the last.
void left_item(Cpu* c) {
    const uint32_t enemy = c->r[3], item = c->r[4];
    if (!cheat(pit_key) || (item != 0x2C && item != 0x30) || memcmp(ppc_ptr(g_room), "dan_", 4)) return;
    const uint32_t npcs = ld32(g_npcs);
    uint32_t other = ld32(npcs + 8);
    for (uint32_t n = ld32(npcs + 4); n; n--, other += 0x748) {
        if (other == enemy || (ld32(other + 8) & 0x40001) != 1 || (int32_t)ld32(other + 0x4F0) <= 0) continue;
        st32(other + 0x574, item), st32(enemy + 0x574, 0), c->r[4] = 0;
        return;
    }
}

// ---- another character or Pixl, or an item in use, by the game's own way without its menu

constexpr uint32_t kFirst = 216, kPixl = 221, kLast = 231;  // characters, then Pixls; 220 is Tippi

// The rules of the quick menu's page of items
bool usable(uint32_t item) {
    constexpr uint32_t kBehind = 0x02000000, kThroughDoor = 0x400;  // the player walks in the background; the way there
    if (ld32(g_player) & kBehind) return false;
    const uint32_t doors = ld32(g_doors);
    if ((item == 0x46 || item == 0x47 || item == 0x48 || item == 0x56) && doors && ld16(doors) & kThroughDoor) return false;
    for (uint32_t i = 0; i < kBagPlaces; i++)
        if (ld16(g_pouch + kBag + 2 * i) == item) return true;
    return false;
}

// The one in the bag that `want` means and that can be chosen, or 0
uint32_t wanted(uint32_t want) {
    if (want >= kFirstItem && want <= kLastItem) return usable(want) ? want : 0;
    const bool pixl = want == kNextPixl || want >= kPixl;
    const uint32_t slots = g_pouch + (pixl ? 0xC4 : 0xB4);
    const int count = pixl ? 16 : 4;
    const auto id = [&](int i) { return (uint32_t)ld16(slots + 4 * i + 2); };
    int now = -1;
    for (int i = 0; i < count; i++)
        if (id(i) && (pixl ? ld8(slots + 4 * i + 1) != 0 : id(i) == kFirst + ld8(g_player + 0x38))) now = i;
    for (int n = 1; n < count + (now < 0); n++) {
        const int i = (now + n) % count;
        if (id(i) >= kFirst && id(i) <= kLast && ld8(slots + 4 * i) && (want <= kNextPixl || id(i) == want)) return id(i);
    }
    return 0;
}
// The game's own answer, which its menu asks for: not while the one that is out can't be seen, for example.
bool pixl_can_change(Cpu* c) {
    return aside(c, g_can_change);
}
void quick_buttons(Cpu* c) {  // "Were 1 and 2 pressed?" Then the game sees if the player may change now and pauses.
    g_next = 0;
    const uint32_t want = wish.load(std::memory_order_relaxed);
    if (!want) return;
    const uint32_t next = wanted(want & ~kAloud);
    if (!next) return g_refused = g_refused || want & kAloud, void(wish = 0);
    if (next >= kPixl && !pixl_can_change(c)) return;
    g_next = next, c->r[3] = 1;
}
// The menu was opened, or was not for `g_next`: r4 is the next step of the game's quick menu, r3 its data.
void quick_step(Cpu* c) {
    if (!g_next) return;
    st32(c->r[3] + 0x2C, g_next);
    c->r[4] = g_next < kFirst ? 0x28 : 0x14;
    if (g_next >= kPixl) {  // the menu marks only Pixls in the bag
        uint32_t before = 0;
        for (uint32_t slot = g_pouch + 0xC4; slot < g_pouch + 0x104; slot += 4) {
            if (ld8(slot + 1)) before = ld16(slot + 2);
            st8(slot + 1, ld16(slot + 2) == g_next);
        }
        st32(c->r[3] + 0x34, before), c->r[4] = 0x1E;
    }
    g_next = 0, wish = 0;
}

constexpr uint32_t kMenuButton = 0x1000, kMenuCall = 0x178, kOwnMenuCall = 0x48000028, kPageStep = 0x3C, kPageEnd = 0x67C;
uint32_t g_page_work = 0;
bool g_map_asked = false, g_page_is_ours = false;
void map_button(Cpu* c) {
    g_map_asked = false;
    const bool map = map_hold::wanted();
    if (!map && !map_hold::menu_wanted()) return;
    if (c->r[3] & kMenuButton) return map_hold::forget();
    g_map_asked = map, c->r[3] |= kMenuButton;
}
void map_opens(Cpu* c) {
    if (!std::exchange(g_map_asked, false)) return map_hold::forget();
    map_hold::opened();
    sound(c, "SFX_SYS_MENU_OPEN1");
    st32(ld32(c->r[13] + (int16_t)g_page_work) + 0x1C, kPageStep);
    c->pc = 0;
}
void map_stays(Cpu* c) {
    const bool was = map_hold::holds();
    if (!was && !g_page_is_ours) return;
    const bool stays = map_hold::stays();
    if (was && !stays) sound(c, "SFX_SYS_MENU_CLOSE1");
    c->r[3] = stays, c->pc = 0;
}

constexpr uint32_t kAll = 0xFFFFFFFF, kCall = 0xFC000003, kBranch = 0xFC000002, kUpper = 0xFFFF0000;

void a_sound(Cpu* c) {  // name, volume, side, later, place, ...
    if (!console::aside::running() && sound_texts.load(std::memory_order_relaxed)) captions::heard(c->r[3], c->r[7], ld32(g_cameras + 4 * 5));
}

}  // namespace

const std::vector<Place> kPlaces = {
    {"__spsndSFXOn", 0, 0x9421FFA0, 0xFFFFFFFF, a_sound},
    {"seq_logoMain", 0x128, 0x48000001, kCall, first_fade}, {"seq_logoMain", 0x1C4, 0x7C662010, kAll, button_time},
    {"seq_logoMain", 0x1E8, 0x41820014, kAll, button_pressed}, {"seq_logoMain", 0x1F0, 0x38030001, kAll, next_screen},
    {"seq_loadMain", 0x8C, 0x48000001, kCall, new_game}, {"seq_loadMain", 0xF4, 0x48000001, kCall, new_game},
    {"msgMain", 0x1C4, 0x5460077B, kAll, write_page}, {"msgMain", 0x3C0, 0x5460077B, kAll, write_page},
    {"msgMain", 0x390, 0x546305AE, kAll, scenes::turns_page}, {"msgWindow_Main", 0x320, 0x546305AE, kAll, scenes::leaves_page},
    {"msgWindow_Clear_Main", 0x168, 0x546305AE, kAll, scenes::leaves_page},
    {"wpadGetButtonsHeldRepeat", 0, 0x1C030840, kAll, scenes::asks}, {"wpadGetButtonsPressed", 0x10, 0x4E800020, kAll, scenes::pressed},
    {"msgReadTags", 0xE5C, 0x9803F242, kAll, question, 0x11C8, korean_question},
    {"pouchAddHp", 0, 0x3CA00000, kUpper, add_hp}, {"marioCheckIfCanTakeDamage", 0x164, 0x4E800020, kAll, can_be_hurt, 0x184},
    {"pouchMain", 0, 0x9421FFE0, kAll, every_step}, {"pouchMain", 0x18, 0x2C030000, kAll, flip_card}, {"pouchMain", 0x60, 0x2C030000, kAll, flip_card},
    {"npcTakeDamage", 0xBFC, 0x901804F0, kAll, enemy_hp},
    {"pausewinUpdate", 0x250, 0x2C030000, kAll, quick_buttons}, {"pausewinUpdate", 0x2A8, 0x9083001C, kAll, quick_step},
    {"pausewinUpdate", 0x4F0, 0x41800010, kAll, used_item},
    {"pausewinUpdate", 0xF4, 0x546004E7, kAll, map_button}, {"pausewinUpdate", kMenuCall, 0x48000000, kBranch, map_opens, 0, nullptr, kPageEnd},
    {"pausewinUpdate", 0x65C, 0x48000001, kCall, map_stays, 0, nullptr, 0x660},
    {"itemHandlePickupEffect", 0x8C, 0x48000001, kCall, picked_coins}, {"itemHandlePickupEffect", 0x120, 0x48000001, kCall, picked_coins},
    {"itemBlkGiveContainingItem", 0x150, 0x48000001, kCall, picked_coins}, {"itemBlkGiveContainingItem", 0x15C, 0x48000001, kCall, picked_coins},
    {"mobj_blk", 0x444, 0x48000001, kCall, picked_coins},
    {"mobj_blk_multicoin", 0x184, 0x48000001, kCall, picked_coins}, {"mobj_blk_multicoin", 0x2B8, 0x48000001, kCall, picked_coins},
    {"npcHandleHitXp", 0x98, 0x80030010, kAll, enemy_points},
    {"evt_shop_howzit_select_item", 0x1B8, 0x7F83E378, kAll, price}, {"evt_shop_get_buy_price", 0x40, 0x48000001, kCall, price},
    {"evt_shop_get_card_bag", 0x134, 0x7EE3BB78, kAll, price}, {"evt_shop_select_card", 0x1A8, 0x48000001, kCall, price},
    {"evt_shop_get_map_info", 0xF8, 0x7F83E378, kAll, price}, {"evt_shop_flimm_select_item", 0xF8, 0x7F83E378, kAll, price},
    {"evt_shop_select_item", 0xF8, 0x7F83E378, kAll, price}, {"evt_choco_machine_get_bar", 0x110, 0x48000001, kCall, price},
    {"evt_shop_wait_coin_sfx", 0x30, 0x2C0303E7, kAll, paid},
    {"select_disp", 0x850, 0x4CC63182, kAll, price, 0x85C},
    {"marioSpeedFactor", 0x98, 0xFC20F890, kAll, speed_factor},
    {"marioJump", 0xA8, 0xC01F0CD8, kAll, jump_time}, {"marioJump", 0x1D4, 0xD01F0CE0, kAll, jump_height},
    {"marioStatusApplyStatuses", 0, 0x9421FFE0, kAll, new_status},
    {"hudMain", 0x34, 0x2C030000, kAll, hud_step}, {"hudMain", 0x468, 0x41820118, kAll, clock_second},
    {"hudDisp", 0x140, 0x2C030000, kAll, warning}, {"hudDisp", 0x1EC, 0x2C030000, kAll, warning},
    {"an2_dark", 0xFC, 0x54000739, kAll, darkness},
    {"marioStylish", 0x164, 0x28030009, kAll, shaken}, {"npcDropItem", 0, 0x94210000, kUpper, left_item}, {"itemNoEffect", 0, 0x94210000, kUpper, no_effect},
    {"marioUpdateKeyData", 0x380, 0x889A0316, kAll, direction}, {"npcEntryFromSetupEnemy", 0, 0x94210000, kUpper, enemy_comes}, {"dispDraw", 0, 0x94210000, kUpper, before_camera},
    {"mapDisp", 0x40C, 0x388100F8, kAll, corners_seen}};

bool find_sites(const recomp::Program& program, const console::Map& map, std::vector<recomp::Site>& sites, std::string& err) {
    sites.clear();
    const auto find = [&](const char* name, uint32_t& at) {
        const auto it = map.find(name);
        if (it == map.end()) return err = std::string("the program's map has no ") + name, false;
        return at = it->second, true;
    };
    scenes::Addresses at_scenes;
    if (!find("pouch", g_pouch) || !find("story", g_story) || !find("npcs", g_npcs) || !find("mapName", g_room) || !find("player", g_player) || !find("cameras", g_cameras)
        || !find("itemDataTable", g_items) || !find("nowSeq", at_scenes.now) || !find("nextMap", at_scenes.next_map) || !find("titleName", at_scenes.title_name)) return false;
    at_scenes.player = g_player;
    scenes::known_at(at_scenes);
    const auto word = [&](uint32_t a) { return program.inText(a) ? program.word(a) : 0; };
    uint32_t at = 0;
    for (const Place& s : kPlaces) {
        if (!find(s.function, at)) return false;
        const auto good = [&](uint32_t offset) { return (word(at + offset) & s.mask) == s.code; };
        const bool other = s.other && !good(s.offset);
        const uint32_t offset = other ? s.other : s.offset;
        if (!good(offset)) return err = std::string("the program is not as expected in ") + s.function, false;
        sites.push_back({at + offset, other && s.run_other ? s.run_other : s.run, s.to ? at + s.to : 0});
    }
    if (!find("msgSearch", at) || !find("pixlCanChange", g_can_change) || !find("__spsndSFXOn", g_sound) || !find("evtDoorWp", g_doors)) return false;
    if (word(at + 0x18) >> 16 != 0x83ED) return err = "the program is not as expected in msgSearch", false;  // lwz r31, ..(r13)
    g_message_place = word(at + 0x18) & 0xFFFF;
    if (!find("pausewinUpdate", at)) return false;
    if (word(at + kMenuCall + 4) >> 16 != 0x806D || word(at + kMenuCall + 8) != (0x38000000 | kPageStep) || word(at + kMenuCall + 12) != 0x9003001C || word(at + kMenuCall + 16) != (0x48000000 | (kPageEnd - kMenuCall - 16)))
        return err = "the program is not as expected in pausewinUpdate", false;
    g_page_work = word(at + kMenuCall + 4) & 0xFFFF;
    g_page_is_ours = word(at + kMenuCall) == kOwnMenuCall;
    if (!find("hudMain", at)) return false;
    if (word(at + 0x7C) >> 16 != 0x808D) return err = "the program is not as expected in hudMain", false;
    g_hud = word(at + 0x7C);
    std::sort(sites.begin(), sites.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    return true;
}

void set_seen(float x, float y) { wide = x, tall = y; }
bool switching() { return g_next; }
void state_loaded() { forget_gifts(), map_hold::state_loaded(), wish = 0, g_refused = false; }

std::vector<Item> items() {
    std::vector<Item> all;
    const uint32_t messages = g_messages;
    if (!messages || !in_game()) return all;
    const std::lock_guard<std::mutex> lock(g_waiting_mutex);
    for (uint32_t number = kFirstItem; number <= kLastItem; number++) {
        std::string name = item_names::name(messages, g_items + kItemSize * number);
        if (name.empty()) continue;
        int held = (int)std::count(g_waiting.begin(), g_waiting.end(), number);
        for (uint32_t i = 0; i < kBagPlaces; i++) held += ld16(g_pouch + kBag + 2 * i) == number;
        all.push_back({number, std::move(name), held});
    }
    return all;
}
std::string message(std::string_view key) {
    const uint32_t messages = g_messages;
    return messages ? item_names::message(messages, key) : "";
}
std::string item_name(uint32_t number) {
    const uint32_t messages = g_messages;
    return messages && number < kItems ? item_names::name(messages, g_items + kItemSize * number) : "";
}
int item_icon(uint32_t number) { return g_items && number < kItems ? ld16(g_items + kItemSize * number + 4) : -1; }
std::string where() {
    if (!g_room) return "";
    static std::string last;
    const std::string next = scenes::next_room(), story = ", story " + std::to_string((int32_t)ld32(g_story));
    if (!next.empty()) return "to " + next + (last.empty() ? "" : " from " + last) + story;
    if (scenes::state() & scenes::kInRoom) return (last = scenes::name_at(g_room)) + story;
    return last.empty() ? "none yet" : "none, the last was " + last;
}
bool give_item(uint32_t number) {
    const std::lock_guard<std::mutex> lock(g_waiting_mutex);
    size_t room = 0;
    for (uint32_t i = 0; i < kBagPlaces; i++) room += !ld16(g_pouch + kBag + 2 * i);
    if (!in_game() || number < kFirstItem || number > kLastItem || g_waiting.size() >= room) return false;
    g_waiting.push_back(number), g_any_waiting = true;
    return true;
}

bool set_option(const std::string& name, int value) {
    if (name == "frame_rate") return rate::want(value), true;
    if (name == "level_map") return map_hold::set_on(value != 0), true;
    if (name == "talk_on") return scenes::set_talk_on(value != 0), true;
    if (name == "hold_again") return scenes::set_hold(value != 0), true;
    for (const auto& o : kOptions)
        if (name == o.name) return o.value->store(value, std::memory_order_relaxed), true;
    if (name == "give_item") return give_item((uint32_t)value);
    if (name == "give") return gifts.fetch_or(value), true;
    if (name == "switch") return g_waited = 0, wish = value, true;
    if (name == "refused") return g_refused = value != 0, true;
    return false;
}

}  // namespace mods
