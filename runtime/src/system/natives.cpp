// SPDX-License-Identifier: MPL-2.0
#include "natives.h"

#include <algorithm>
#include <cstring>
#include <sstream>

#include "../guest_map.h"
#include "../hardware.h"
#include "../runtime.h"
#include "devices.h"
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

// memcpy (to, from, size); the ranges may overlap. The game copies a picture that the graphics chip has made without
// DCInvalidateRange: the doors of Flipside Tower while they open. A Wii has it in memory by then.
void copy_memory(Cpu* c) {
    const uint32_t to = c->r[3], from = c->r[4], size = c->r[5];
    if (!size) return;
    if (g_cache_dropped) g_cache_dropped(from, size);
    std::memmove(ppc_ptr(to), ppc_ptr(from), size);
}

const struct { const char* name; PpcFunc run; } kNatives[] = {
    {"SelectThread", select_thread}, {"OSLoadContext", load_context}, {"OSLink", link_module},
    {"DCFlushRange", cache_written}, {"DCFlushRangeNoSync", cache_written}, {"DCInvalidateRange", cache_dropped}, {"memcpy", copy_memory},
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

bool map_of(const std::string& program, Map& map) {
    static const char* const maps[] = {
#include "maps.inc"
    };
    std::string err;
    for (const char* m : maps)
        if (std::string(m).find("program " + program + "\n") != std::string::npos) return read_map(m, map, err);
    return false;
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
    for (const char* name : {"SelectThread", "OSLoadContext", "OSLink", "RealMode", "DCFlushRange", "DCInvalidateRange", "memcpy"})
        if (!map.count(name)) return err = std::string("the program's map has no ") + name, false;
    return true;
}

std::vector<recomp::Native> find_natives(const Map& map) {
    std::vector<recomp::Native> found;
    for (const auto& [name, address] : map) {
        PpcFunc run = nullptr;
        for (const auto& n : kNatives) if (name == n.name) run = n.run;
        for (const auto& n : kRemoteFunctions) if (name == n.name) run = n.run;
        if (!run && (name.starts_with("WPAD") || name.starts_with("KPAD"))) run = does_nothing;
        if (run) found.push_back({address, run});
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    return found;
}

recomp::CodePatch changes(const Map& map) {
    recomp::CodePatch patch;
    const auto screens = map.find("seq_logoMain"), title = map.find("seqTitleInitLayout");
    if (screens == map.end() || title == map.end()) return patch;
    const auto write = [&](uint32_t at, uint32_t code) { patch.writes.push_back({at, {uint8_t(code >> 24), uint8_t(code >> 16), uint8_t(code >> 8), uint8_t(code)}}); };
    // Step 0 fades the first screen in: now it makes the picture black at once. Step 2 lets the game load its common files
    // and shows the screen until a button is pressed: now it goes on to step 9 without waiting. That one waits until the
    // files are there, and then looks for the save file.
    write(screens->second + 0x108, 0x38600012);  // li r3, 18: the fade of step 8, to black
    write(screens->second + 0x110, 0x38800001);  // li r4, 1: ms
    write(screens->second + 0x1B8, 0x38C00000);  // li r6, 0: ms until a button counts
    write(screens->second + 0x1E8, 0x60000000);  // nop: as if one was pressed
    write(screens->second + 0x1F0, 0x38030007);  // addi r0, r3, 7: the next step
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
    patch.key = "start-up screens 1, title screen 1";
    return patch;
}

void set_module(wii::Module module) { g_module = std::move(module); }

}  // namespace console
