// SPDX-License-Identifier: MPL-2.0
#include "natives.h"

#include <algorithm>
#include <cstring>
#include <sstream>

#include "../guest_map.h"
#include "../runtime.h"
#include "threads.h"
#include "trace.h"

namespace console {

uint32_t (*g_buttons)() = nullptr;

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

// ---- The remotes. These functions stand in for the library that talks to them over radio, until the input package
// replaces them: one remote is there, lies flat and has the buttons of g_buttons.
void does_nothing(Cpu* c) { c->r[3] = 0; }
void yes(Cpu* c) { c->r[3] = 1; }
constexpr int32_t kNoRemote = -1;
constexpr uint32_t kNoExtension = 253;

void probe(Cpu* c) {
    const bool first = c->r[3] == 0;
    if (c->r[4]) st32(c->r[4], first ? 0 : kNoExtension);
    c->r[3] = first ? 0 : (uint32_t)kNoRemote;
}

void read_remote(Cpu* c) {
    constexpr uint32_t kSampleSize = 0x84;
    const uint32_t to = c->r[4];
    memset(ppc_ptr(to), 0, kSampleSize);
    if (c->r[3]) {
        st8(to + 0x5C, kNoExtension), st8(to + 0x5D, (uint8_t)kNoRemote);
        c->r[3] = 0;
        return;
    }
    const uint32_t held = g_buttons ? g_buttons() : 0, before = machine.held_buttons;
    machine.held_buttons = held;
    st32(to, held), st32(to + 4, held & ~before), st32(to + 8, before & ~held);
    stf32(to + 0x0C, 1), stf32(to + 0x18, 1), stf32(to + 0x54, 1);  // gravity
    c->r[3] = 1;
}

const struct { const char* name; PpcFunc run; } kNatives[] = {
    {"SelectThread", select_thread}, {"OSLoadContext", load_context}, {"OSLink", link_module},
    {"RealMode", does_nothing},  // sets up the address translation
    {"OSPanic", panic}, {"__assert2", panic}, {"OSFatal", fatal_message},
    {"KPADRead", read_remote}, {"WPADProbe", probe}, {"WPADIsDpdEnabled", yes}};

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

bool find_addresses(const Map& map, Addresses& a, std::string& err) {
    const struct { const char* name; uint32_t* to; } wanted[] = {
        {"__OSDispatchInterrupt", &a.interrupt_handler}, {"DecrementerExceptionCallback", &a.timer_handler}, {"AlarmQueue", &a.alarms}, {"Reschedule", &a.scheduler_off},
        {"RunQueueHint", &a.changed}, {"RunQueueBits", &a.ready_priorities}, {"RunQueue", &a.ready_queues}, {"IdleContext", &a.idle_context}, {"SwitchThreadCallback", &a.switch_callback}};
    for (const auto& w : wanted) {
        const auto it = map.find(w.name);
        if (it == map.end()) return err = std::string("the program's map has no ") + w.name, false;
        *w.to = it->second;
    }
    for (const char* name : {"SelectThread", "OSLoadContext", "OSLink", "RealMode"})
        if (!map.count(name)) return err = std::string("the program's map has no ") + name, false;
    return true;
}

std::vector<recomp::Native> find_natives(const Map& map) {
    std::vector<recomp::Native> found;
    for (const auto& [name, address] : map) {
        PpcFunc run = nullptr;
        for (const auto& n : kNatives) if (name == n.name) run = n.run;
        if (!run && (name.starts_with("WPAD") || name.starts_with("KPAD"))) run = does_nothing;
        if (run) found.push_back({address, run});
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    return found;
}

void set_module(wii::Module module) { g_module = std::move(module); }

}  // namespace console
