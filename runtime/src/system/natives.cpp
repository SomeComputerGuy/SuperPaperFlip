// SPDX-License-Identifier: MPL-2.0
#include "natives.h"

#include <algorithm>
#include <cstring>
#include <sstream>

#include "../guest_map.h"
#include "../hardware.h"
#include "../runtime.h"
#include "arithmetic.h"
#include "devices.h"
#include "mods.h"
#include "remote.h"
#include "threads.h"
#include "trace.h"

namespace console {

namespace {

wii::Module g_module;

std::string text(uint32_t address) { return address ? std::string((const char*)ppc_ptr(address), strnlen((const char*)ppc_ptr(address), 200)) : ""; }

// Threads change in select_thread; what is left are the ends of the interrupt handlers, which return here.
void load_context(Cpu*) {
    if (!interrupted()) fatal("the game loads registers outside an interrupt");
}

// OSPanic and __assert2 (file, line, message, ...), OSFatal (colours, message)
void panic(Cpu* c) { fatal("the game stops: %s, line %u: %s", text(c->r[3]).c_str(), c->r[4], text(c->r[5]).c_str()); }
void fatal_message(Cpu* c) { fatal("the game stops: %s", text(c->r[5]).c_str()); }

// OSLink(module, bss): the module is linked already, for a fixed place. This puts it there and leaves the header on the
// game's heap as the game's own function would.
void link_module(Cpu* c) {
    constexpr uint32_t kLast = 0x800030CC, kFirst = 0x800030C8;
    const uint32_t header = c->r[3], count = ld32(header + 0x0C);
    if (count != g_module.sections.size() || ld32(header) != 1) fatal("the game links another module");
    memset(ppc_ptr(g_module.bss), 0, g_module.bssSize);
    for (const wii::Module::Section& s : g_module.sections)
        if (s.offset) memcpy(ppc_ptr(s.addr), g_module.image.data() + s.offset, s.size);

    const uint32_t before = ld32(kLast);
    st32(before ? before + 4 : kFirst, header);
    st32(header + 8, before);
    st32(header + 4, 0);
    st32(kLast, header);
    for (uint32_t field : {0x10, 0x24, 0x28}) st32(header + field, ld32(header + field) + header);  // tables
    if (ld32(header + 0x1C) >= 3) st32(header + 0x48, ld32(header + 0x48) + header);
    const uint32_t sections = ld32(header + 0x10), imports = ld32(header + 0x28);
    st8(header + 0x33, 0);
    for (uint32_t i = 1; i < count; i++) {
        const wii::Module::Section& s = g_module.sections[i];
        if (s.addr) st32(sections + 8 * i, s.addr | s.code);
        if (s.addr && !s.offset) st8(header + 0x33, (uint8_t)i);
    }
    for (uint32_t i = 0; i < ld32(header + 0x2C); i += 8) st32(imports + i + 4, ld32(imports + i + 4) + header);
    for (uint32_t k = 0; k < 3; k++)  // the functions for its start, its end and a missing link
        if (const uint8_t section = ld8(header + 0x30 + k)) st32(header + 0x34 + 4 * k, ld32(header + 0x34 + 4 * k) + g_module.sections[section].addr);
    c->r[3] = 1;
}

void does_nothing(Cpu* c) { c->r[3] = 0; }

// DCFlushRange, DCFlushRangeNoSync, DCInvalidateRange (address, size)
void cache_written(Cpu* c) {
    hardware::flush_pipe(c);  // for the commands before it the old bytes count
    if (g_cache_written) g_cache_written(c->r[3], c->r[4]);
}
void cache_dropped(Cpu* c) {
    if (g_cache_dropped) g_cache_dropped(c->r[3], c->r[4]);
}

// The game's own functions. A state may have been saved in one, before it was ours: the thread then goes on in it, as in any other (threads.h).
PpcFunc g_own_copy = nullptr, g_own_compare = nullptr, g_own_find = nullptr, g_own_quick_menu = nullptr;
bool goes_on(Cpu* c, PpcFunc own) {
    if (!calls_again()) return false;
    if (!own) fatal("this state was saved inside a function that only the compiled game has");  // headless --interpret
    own(c);
    return true;
}

// memcpy (to, from, size); the ranges may overlap. The game copies a picture that the graphics chip has made without
// DCInvalidateRange: the doors of Flipside Tower while they open. A Wii has it in memory by then.
void copy_memory(Cpu* c) {
    if (goes_on(c, g_own_copy)) return;
    const uint32_t to = c->r[3], from = c->r[4], size = c->r[5];
    if (!size) return;
    if (g_cache_dropped) g_cache_dropped(from, size);
    std::memmove(ppc_ptr(to), ppc_ptr(from), size);
}

// strcmp (a, b)
int32_t compare(uint32_t a, uint32_t b) {
    const uint8_t *x = ppc_ptr(a), *y = ppc_ptr(b);
    while (*x == *y && *x) x++, y++;
    return *x - *y;
}
void compare_texts(Cpu* c) {
    if (!goes_on(c, g_own_compare)) c->r[3] = (uint32_t)compare(c->r[3], c->r[4]);
}

uint32_t g_map_work = 0;  // where the game keeps the address of its rooms

// hitNameToPtr (name): the first shape of the room to run into that has this name, or 0. The game's scripts ask for them by name all the
// time, and it compares the name with that of each: a quarter of what a room costs.
void find_shape(Cpu* c) {
    if (goes_on(c, g_own_find)) return;
    constexpr uint32_t kGroup = 0x34C, kActive = 0x698;                     // the two groups of rooms; the number of the one in use
    constexpr uint32_t kRoom = 0x1A4, kCount = 0x188, kShapes = 0x18C;      // a room in the group; its shapes
    constexpr uint32_t kShape = 0x114, kGone = 0x80, kPart = 8;             // a shape: its flags at 0, its part of the room's file, whose first word is the name
    const uint32_t name = c->r[3];
    c->r[3] = 0;
    if (!name) return;
    const uint32_t work = ld32(g_map_work), group = work + ld32(work + kActive) * kGroup, rooms = ld32(group);
    const uint8_t first = ld8(name);
    for (uint32_t i = 0; (int32_t)i < (int32_t)rooms; i++) {
        const uint32_t room = group + i * kRoom, count = ld32(room + kCount);
        uint32_t shape = ld32(room + kShapes);
        for (uint32_t n = 0; (int32_t)n < (int32_t)count; n++, shape += kShape) {
            if (ld16(shape) & kGone) continue;
            const uint32_t its = ld32(ld32(shape + kPart));
            if (ld8(its) == first && !compare(its, name)) return void(c->r[3] = shape);
        }
    }
}

// charPixlItemWinOpen: the quick menu, which stays closed when the player has chosen without it
void quick_menu(Cpu* c) {
    if (goes_on(c, g_own_quick_menu) || mods::switching()) return;
    if (!g_own_quick_menu) fatal("the quick menu needs the compiled game");  // headless --interpret
    g_own_quick_menu(c);
}

const struct { const char* name; PpcFunc run; PpcFunc* own = nullptr; } kNatives[] = {
    {"SelectThread", select_thread}, {"OSLoadContext", load_context}, {"OSLink", link_module},
    {"DCFlushRange", cache_written}, {"DCFlushRangeNoSync", cache_written}, {"DCInvalidateRange", cache_dropped}, {"memcpy", copy_memory, &g_own_copy},
    {"strcmp", compare_texts, &g_own_compare}, {"hitNameToPtr", find_shape, &g_own_find},
    {"charPixlItemWinOpen", quick_menu, &g_own_quick_menu},
    {"RealMode", does_nothing},  // sets up the address translation
    {"OSPanic", panic}, {"__assert2", panic}, {"OSFatal", fatal_message}};

}  // namespace

bool read_map(const std::string& text, Map& map, std::string& err) {
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        if (line.empty() || line[0] == '#' || line.starts_with("program ")) continue;
        std::istringstream words(line);
        std::string name, kind;
        uint32_t address = 0;
        if (!(words >> name >> kind >> std::hex >> address) || (kind != "func" && kind != "data")) return err = "the program's map is damaged: " + line, false;
        map[name] = address;
    }
    return true;
}

static constexpr const char* kMaps[] = {
#include "maps.inc"
};

bool map_of(const std::string& program, Map& map) {
    std::string err;
    for (const char* m : kMaps)
        if (std::string(m).find("program " + program + "\n") != std::string::npos) return read_map(m, map, err);
    return false;
}

std::vector<Map> all_maps() {
    std::vector<Map> all;
    std::string err;
    for (const char* m : kMaps)
        if (Map map; read_map(m, map, err)) all.push_back(std::move(map));
    return all;
}

bool fits(const recomp::Program& program, const Map& map) {
    constexpr struct { const char* function; uint32_t offset, mask, code; } kWords[] = {
        {"seqTitleInitLayout", 0x2E0, ~0u, 0x90030094}, {"seqTitleInitLayout", 0x320, ~0u, 0x38A00001}, {"seqTitleInitLayout", 0x324, ~0u, 0x8063002C}, {"seqTitleInitLayout", 0x328, ~0u, 0x389E00CC},
        {"seqTitleInitLayout", 0x32C, ~0u, 0x80630010}, {"pausewinUpdate", 0xFC, 0xFC000003, 0x48000001}, {"pausewinUpdate", 0x178, 0xFC000003, 0x48000001}, {"pausewinGetOpenButtonMask", 0, ~0u, 0x38600010},
        {"pluswinMain", 0x1C0, ~0u, 0x546006F7}, {"pluswinKeyItemMain", 0x764, ~0u, 0x546006F7}, {"pluswinChapterCtrlMain", 0xC8, ~0u, 0x546006F7}, {"pluswinCardBgMain", 0x27C, ~0u, 0x546006F7},
        {"pluswinRecipesMain", 0x9C, ~0u, 0x546006F7}, {"pluswinMapsMain", 0x268, ~0u, 0x546006F7}};
    for (const auto& w : kWords) {
        const auto it = map.find(w.function);
        if (it == map.end() || !program.inText(it->second + w.offset) || (program.word(it->second + w.offset) & w.mask) != w.code) return false;
    }
    for (const recomp::Native& n : find_natives(map))
        if (!program.inText(n.address)) return false;
    return true;
}

bool find_addresses(const Map& map, Addresses& a, std::string& err) {
    const struct { const char* name; uint32_t* to; } wanted[] = {
        {"__OSDispatchInterrupt", &a.interrupt_handler}, {"DecrementerExceptionCallback", &a.timer_handler}, {"AlarmQueue", &a.alarms}, {"Reschedule", &a.scheduler_off},
        {"RunQueueHint", &a.changed}, {"RunQueueBits", &a.ready_priorities}, {"RunQueue", &a.ready_queues}, {"IdleContext", &a.idle_context}, {"SwitchThreadCallback", &a.switch_callback}};
    for (const auto& w : wanted) {
        const auto it = map.find(w.name);
        if (it == map.end()) return err = std::string("the program's map has no ") + w.name, false;
        *w.to = it->second;
    }
    for (const char* name : {"SelectThread", "OSLoadContext", "OSLink", "RealMode", "DCFlushRange", "DCInvalidateRange", "memcpy", "strcmp", "hitNameToPtr", "mapWork", "charPixlItemWinOpen"})
        if (!map.count(name)) return err = std::string("the program's map has no ") + name, false;
    return true;
}

std::vector<recomp::Native> find_natives(const Map& map) {
    std::vector<recomp::Native> found;
    if (const auto work = map.find("mapWork"); work != map.end()) g_map_work = work->second;
    for (const auto& [name, address] : map) {
        PpcFunc run = nullptr;
        PpcFunc* own = nullptr;
        bool exact = false;
        for (const auto& n : kNatives) if (name == n.name) run = n.run, own = n.own;
        for (const auto& n : kRemoteFunctions) if (name == n.name) run = n.run;
        for (const Arithmetic& n : arithmetic()) {
            if (name != n.name) continue;
            run = n.run, own = n.own, exact = true;
            if (n.address) *n.address = address;
        }
        if (!run && (name.starts_with("WPAD") || name.starts_with("KPAD"))) run = does_nothing;
        if (run) found.push_back({address, run, own, exact});
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    return found;
}

recomp::CodePatch changes(const Map& map, bool own_options) {
    recomp::CodePatch patch;
    const auto title = map.find("seqTitleInitLayout");
    if (title == map.end()) return patch;
    const auto write = [&](uint32_t at, uint32_t code) { patch.writes.push_back({at, {uint8_t(code >> 24), uint8_t(code >> 16), uint8_t(code >> 8), uint8_t(code)}}); };
    // The title screen's sky is 460 lines high in the middle of 480: 10 at the top stay black, which televisions of the time
    // did not show. It is the first pane of the layout: where the game looks for two others, it now makes this one 480 high.
    // The room comes from two addresses that were loaded twice.
    write(title->second + 0x2DC, 0x3FA043F0);  // lis r29, 480.0f
    write(title->second + 0x2E0, 0x90040094);  // stw r0, 148(r4): as before, with r4 for r3
    write(title->second + 0x318, 0x38A00001);  // li r5, 1: these four as before, two places earlier
    write(title->second + 0x31C, 0x8063002C);  // lwz r3, 44(r3): the layout
    write(title->second + 0x320, 0x389E00CC);  // addi r4, r30, 204: "pushu_2"
    write(title->second + 0x324, 0x80630010);  // lwz r3, 16(r3): its root pane
    write(title->second + 0x328, 0x81830014);  // lwz r12, 20(r3): the first pane in it, from its link at 4 on
    write(title->second + 0x32C, 0x93AC004C);  // stw r29, 76(r12): its height, at 80
    patch.key = "title screen 1";
    if (!own_options) return patch;
    // "-" opens and closes the menu of "+". It goes on being "-": on the blue stones of 1-3 a script waits for "-" and 1, and there the game
    // does not open the page of "-".
    const uint32_t opens = map.at("pausewinUpdate");
    write(opens + 0xFC, 0x38600000);                               // li r3, 0: Piccolo in use does not stop "+" either
    write(opens + 0x178, 0x48000028);                              // b +0x28: to where "+" opens its menu
    write(map.at("pausewinGetOpenButtonMask"), 0x38601000);        // li r3, 0x1000
    constexpr struct { const char* function; uint32_t offset; } kCloses[] = {
        {"pluswinMain", 0x1C0}, {"pluswinKeyItemMain", 0x764}, {"pluswinChapterCtrlMain", 0xC8}, {"pluswinCardBgMain", 0x27C}, {"pluswinRecipesMain", 0x9C},
        {"pluswinMapsMain", 0x268}, {"minigameRanking", 0x58}, {"minigameRanking", 0x350}, {"minigameRanking", 0xA3C}};
    for (const auto& c : kCloses) write(map.at(c.function) + c.offset, 0x546004E7);  // rlwinm. r0, r3, 0, 19, 19: "-" for "+"
    patch.key += ", menu on - 1";
    return patch;
}

void set_module(wii::Module module) { g_module = std::move(module); }

}  // namespace console
