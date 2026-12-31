// SPDX-License-Identifier: MPL-2.0
#include "state.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <string_view>
#include <utility>

#include "../guest_map.h"
#include "../runtime.h"
#include "../system/remote.h"

namespace hud {

namespace {

// ---- where it is

// The instruction at `offset` in a function makes the address from r13, or if `low` is set, together with the one there.
struct Use { const char* name; uint32_t Addresses::*to; const char* function; uint32_t offset, low = 0; };
constexpr Use kUses[] = {
    {"marioWork", &Addresses::player, "marioKeyOffChk", 0, 4}, {"pouch", &Addresses::bag, "pouchMain", 0x20, 0x28}, {"gp", &Addresses::global, "pausewinUpdate", 0x14},
    {"seqCurrent", &Addresses::sequence, "seqMain", 0x10}, {"seqNext", &Addresses::next_sequence, "seqMain", 0x14}, {"seqWork", &Addresses::sequence_work, "seqMain", 0x34, 0x40},
    {"systemLevel", &Addresses::system_level, "spmarioGetSystemLevel", 0}, {"homebuttonWp", &Addresses::home, "homebuttonMain", 0x18}, {"pausewinWp", &Addresses::pause, "pausewinUpdate", 0xE4},
    {"pluswinWp", &Addresses::plus_menu, "pluswinMain", 0x14}, {"searchWp", &Addresses::search, "searchMain", 0xFC}, {"levelUpWp", &Addresses::level_up, "levelUpCheck", 0x10},
    {"charmWp", &Addresses::charm, "charmCheck", 0x14}, {"caseWp", &Addresses::bars, "sceneCheck", 0x18}, {"camPtrTbl", &Addresses::cameras, "camCheck3d", 0, 8},
    {"evtDoorWp", &Addresses::doors, "doorMoving", 0}, {"windowWp", &Addresses::windows, "windowCheckOpen", 0}, {"hudWp", &Addresses::own_hud, "hudMain", 0x168},
    {"fadeWp", &Addresses::fades, "fadeIsFinish", 0}, {"acWp", &Addresses::actions, "acRunning", 0}};
constexpr uint32_t kRoom = 0x44, kStory = 0x140;  // in the global work

uint32_t with(uint32_t base, uint32_t instruction) { return base + (uint32_t)(int16_t)instruction; }

// lis r13, ori r13: near the start of every program
uint32_t small_data(const recomp::Program& program, uint32_t entry) {
    for (uint32_t a = entry; a < entry + 0x1000 && program.inText(a + 4); a += 4)
        if (program.word(a) >> 16 == 0x3DA0 && program.word(a + 4) >> 16 == 0x61AD) return program.word(a) << 16 | (program.word(a + 4) & 0xFFFF);
    return 0;
}

uint32_t data_word(const recomp::Program& program, uint32_t at) {
    for (const recomp::Section& s : program.sections)
        if (at >= s.addr && at + 4 <= s.end()) {
            const uint8_t* p = &s.bytes[at - s.addr];
            return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        }
    return 0;
}

// ---- the game's memory: what a pointer that leads nowhere has is 0

bool there(uint32_t at, uint32_t size) {
    const auto in = [&](uint32_t base, uint32_t length) { return at >= base && at - base <= length - size; };
    return !(at & 3) && (in(guestmap::kTextBase, guestmap::kTextSize) || in(guestmap::kMem2Base, guestmap::kMem2Size));
}
struct Part {  // of the memory, `size` bytes that are all there, or none
    uint32_t at;
    Part(uint32_t from, uint32_t size) : at(there(from, size) ? from : 0) {}
    explicit operator bool() const { return at; }
    int32_t word(uint32_t o) const { return at ? (int32_t)ld32(at + o) : 0; }
    uint16_t half(uint32_t o) const { return at ? ld16(at + o) : 0; }
    int8_t byte(uint32_t o) const { return at ? (int8_t)ld8(at + o) : 0; }
    float number(uint32_t o) const { return at ? (float)ldf32(at + o) : 0; }
};
Part behind(uint32_t pointer, uint32_t size) { return Part(ld32(pointer), size); }

template <size_t N>
void text(char (&to)[N], uint32_t from) {
    memset(to, 0, N);
    if (from >= guestmap::kTextBase && from < guestmap::kTextBase + guestmap::kTextSize - N) strncpy(to, (const char*)ppc_ptr(from), N - 1);
}

// The score for the next level: ten thousand, then twice two and two and so on
int32_t next_score(int32_t level) {
    int32_t all = 0;
    for (int32_t i = 0; i < std::min(level, 99); i++) all += (i / 2 + 1) * 10000;
    return level < 99 ? all : 0;
}

bool talks(const Part& windows) {
    constexpr uint32_t kEach = 0x48, kShout = 1;  // in passing, the player goes on
    for (uint32_t i = 0; i < 7; i++)
        if (windows.half(i * kEach + 2) & 1 && windows.word(i * kEach + 8) != kShout) return true;
    return false;
}

// acRunning(): an action command that holds the player
bool acts(const Part& actions) {
    const int32_t count = actions.word(0);
    for (int32_t i = 0; i < std::min(count, 64); i++) {
        const Part a((uint32_t)actions.word(4) + 0x40 * i, 0x40);
        const int32_t kind = a.word(4);
        if (a.half(0) & 1 && kind != 9 && kind != 10 && kind != 11 && kind != 16) return true;
    }
    return false;
}

void read_fades(const Part& all, State& s) {
    constexpr uint32_t kEach = 0x90, kFirst = 8;
    for (uint32_t i = 0; i < 2; i++) {  // the second is laid over the first
        const Part f(all ? all.at + kFirst + i * kEach : 0, kEach);
        const uint16_t flags = f.half(0);
        const int32_t kind = f.word(4) & 0xFFFF;
        if (!(flags & 1) || kind < 1 || kind > 40) continue;
        if (kind > 24) {
            if (!(flags & 2) || !(kind & 1)) s.effect = kind & 1 ? 2 : 1;
            continue;
        }
        const float closed = std::clamp(f.number(0x2C), 0.0f, 1.0f);
        const uint32_t colour = (uint32_t)f.word(0x18);
        const bool grey = (kind >= 9 && kind <= 16) || kind > 22, black = !grey && (colour >> 24) + (colour >> 16 & 0xFF) + (colour >> 8 & 0xFF) < 96;
        s.covered = std::max(s.covered, closed);
        if (black) s.dark = std::max(s.dark, closed);
    }
}

Moment moment(const Addresses& at, const State& s, const Part& doors) {
    if (behind(at.home, 8).half(4) & 0x30) return Moment::Home;
    switch (s.sequence) {
        case kLogo: return Moment::Logo;
        case kTitle: return Moment::Title;
        case kFiles: return Moment::Files;
        case kOver: return Moment::Over;
        case kGame: case kChange: break;
        default: return Moment::Start;
    }
    if (s.sequence == kChange || (int32_t)ld32(at.next_sequence) != s.sequence || !s.room[0] || s.stage < 1) return Moment::Change;
    if (s.menu) return Moment::Menu;
    const int32_t search = behind(at.search, 8).word(4);
    if (search >= 1 && search <= 5) return Moment::Search;
    if (behind(at.level_up, 12).word(8) > 0 || behind(at.charm, 4).word(0) > 0) return Moment::Window;
    if (ld32(at.system_level)) return Moment::Message;
    if (doors.half(0) & 0x73CF) return Moment::Door;
    if (talks(behind(at.windows, 7 * 0x48))) return Moment::Talk;
    const Part flat(ld32(at.cameras + 4 * 11), 4);
    if (behind(at.bars, 0x38).word(0x34) || acts(behind(at.actions, 8)) || (s.held && !(flat.word(0) & 0x4000))) return Moment::Scene;
    return Moment::Play;
}

// ---- the running game

struct Seen { uint64_t position; State state; };
constexpr size_t kMost = 16;  // steps whose pictures are not drawn yet
Addresses g_at;
uint64_t (*g_position)() = nullptr;
std::atomic<bool> g_watched{false};
std::mutex g_mutex;
std::deque<Seen> g_steps;
State g_shown{};
uint32_t g_count = 0, g_loads = 0;  // only the game's thread writes them

void step() {
    if (!g_watched.load(std::memory_order_relaxed)) return;
    State s = read(g_at);
    s.steps = ++g_count, s.loads = g_loads;
    const uint64_t position = g_position ? g_position() : 0;
    const std::lock_guard<std::mutex> lock(g_mutex);
    if (g_steps.size() == kMost) g_steps.pop_front();
    g_steps.push_back({position, s});
}

}  // namespace

const char* name(Moment m) {
    static const char* const names[] = {"start", "home", "logo", "title", "files", "over", "change", "menu", "search", "window", "message", "door", "talk", "scene", "play"};
    return names[(int)m];
}

int State::chapter() const {
    constexpr std::string_view kLetters = "hemitaspgnwaanls";
    if (room[2] < '1' || room[2] > '4' || room[3] != '_') return 0;
    for (size_t i = 0; i < kLetters.size(); i += 2)
        if (std::string_view(room).starts_with(kLetters.substr(i, 2))) return (int)i / 2 + 1;
    return 0;
}

int State::pit_floor(bool& flopside) const {
    if (strncmp(room, "dan_", 4)) return 0;
    const int n = numbers[1];
    flopside = n >= 100;
    return n % 100 + 1;
}

bool find(const recomp::Program& program, const console::Map& map, Addresses& to, std::string& err) {
    const auto at = [&](const char* name, uint32_t& a) {
        const auto it = map.find(name);
        if (it == map.end()) return err = std::string("the program's map has no ") + name, false;
        return a = it->second, true;
    };
    const auto word = [&](uint32_t a) { return program.inText(a) ? program.word(a) : 0; };
    uint32_t function = 0;
    const uint32_t small = small_data(program, 0x80006000);
    for (const Use& u : kUses) {
        if (!at(u.name, to.*u.to) || !at(u.function, function)) return false;
        const uint32_t first = word(function + u.offset), base = u.low ? first << 16 : small, last = u.low ? word(function + u.low) : first;
        const uint32_t from = u.low ? first >> 21 & 31 : 13;
        if ((u.low && first >> 26 != 15) || (last >> 16 & 31) != from || with(base, last) != to.*u.to) return err = std::string("the program has ") + u.name + " elsewhere", false;
    }
    if (!at("mapName", to.room) || !at("story", to.story)) return false;
    const uint32_t global = data_word(program, to.global);
    if (global + kRoom != to.room || global + kStory != to.story) return err = "the program has its global work elsewhere", false;
    to.global = global;
    return true;
}

State read(const Addresses& at) {
    State s{};
    s.sequence = (int32_t)ld32(at.sequence), s.stage = (int32_t)ld32(at.sequence_work + 4);
    text(s.room, at.room), text(s.door, at.global + 0x64), text(s.before, at.global + 0xA4);
    if (s.sequence == kChange) text(s.next, ld32(at.sequence_work + 8));
    s.story = (int32_t)ld32(at.story);
    for (uint32_t i = 0; i < std::size(s.flags); i++) s.flags[i] = ld32(at.global + 0x144 + 4 * i);
    memcpy(s.numbers, ppc_ptr(at.global + 0x544), sizeof s.numbers);
    s.card = s.flag(421);

    const Part player(at.player, 0x1490), bag(at.bag, 0x68C), hud = behind(at.own_hud, 0x64);
    for (uint32_t i = 0; i < 3; i++) s.place[i] = player.number(0x5C + 4 * i);
    s.held = player.byte(0x34) > 0 || player.byte(0x35) > 0;
    s.character = (uint8_t)player.byte(0x38), s.pixl = (uint16_t)player.word(0x1488), s.effects = (uint32_t)player.word(0x10);
    if (const int32_t camera = player.word(0x120); camera >= 0 && camera < 15) s.deep = Part(ld32(at.cameras + 4 * camera), 12).half(0xA);

    s.level = bag.word(4), s.attack = bag.word(8), s.hp = bag.word(0xC), s.most_hp = bag.word(0x10), s.flip = bag.word(0x14), s.score = bag.word(0x18), s.coins = bag.word(0x1C);
    s.tokens = bag.word(0x688), s.next_score = next_score(s.level);
    for (uint32_t i = 0; i < 32; i++) s.key_items[i] = (int16_t)bag.half(0x20 + 2 * i);
    for (uint32_t i = 0; i < 10; i++) s.items[i] = (int16_t)bag.half(0x60 + 2 * i);
    for (uint32_t i = 0; i < 4; i++) s.characters |= (bag.byte(0xB4 + 4 * i) != 0) << i;
    for (uint32_t i = 0; i < 16; i++)
        if (const uint32_t which = bag.half(0xC4 + 4 * i + 2) - 220u; which < 12 && bag.byte(0xC4 + 4 * i)) s.pixls |= 1u << which;
    for (uint32_t i = 0; i < 2; i++) s.maps_owned[i] = (uint32_t)bag.word(0x30C + 4 * i), s.maps_found[i] = (uint32_t)bag.word(0x314 + 4 * i);
    for (uint32_t i = 0; i < 8; i++) s.cards[i] = (uint32_t)bag.word(0x328 + 4 * i);
    s.shown_hp = hud.word(0x50), s.shown_most_hp = hud.word(0x54), s.shown_coins = hud.word(0x58), s.shown_score = hud.word(0x5C);

    s.menu = behind(at.pause, 0x40).word(0x1C);
    if (s.menu == kPlusMenu) s.menu_page = behind(at.plus_menu, 0x88).word(0x84);
    const Part doors = behind(at.doors, 0x57C);
    if (s.in_room()) s.pipes_on = (uint32_t)doors.word(0x364), s.doors_on = (uint32_t)doors.word(0x474);
    read_fades(behind(at.fades, 0x25C), s);
    s.moment = moment(at, s, doors);
    return s;
}

void connect(const Addresses& from, uint64_t (*position)()) {
    g_at = from, g_position = position;
    console::g_on_step = step;
}

void watch(bool on) {
    if (g_watched.exchange(on) == on) return;
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_steps.clear(), g_shown = {}, g_shown.loads = g_loads;
}

void forget() {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_loads++;
    g_steps.clear(), g_shown = {}, g_shown.loads = g_loads;
}

State shown(uint64_t drawn) {
    const std::lock_guard<std::mutex> lock(g_mutex);
    bool went_black = false;
    for (; !g_steps.empty() && g_steps.front().position <= drawn; g_steps.pop_front()) g_shown = g_steps.front().state, went_black |= g_shown.covered >= 1;
    State s = g_shown;
    s.went_black = went_black;
    return s;
}

}  // namespace hud
