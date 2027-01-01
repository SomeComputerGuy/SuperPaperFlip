// SPDX-License-Identifier: MPL-2.0
#include "system.h"

#include <cstdio>

#include "../runtime.h"
#include "boot.h"
#include "own_words.h"
#include "threads.h"
#include "trace.h"

namespace console {

Machine machine;
Trace g_trace = nullptr;

void trace_event(const Cpu* c, const char* what, uint32_t a, uint32_t b) { g_trace(now(c), what, a, b); }

static thread_local uint32_t g_nested = 0;
uint32_t nested_calls() { return g_nested; }
void set_nested_calls(uint32_t calls) { g_nested = calls; }

void call_game(Cpu* c, uint32_t address) {
    c->pc = address;
    g_nested++;
    ppc_dispatch(c);
    g_nested--;
}

namespace {
Start g_start;
}

bool prepare(const Start& start, std::string& err) {
    g_start = start;
    machine = Machine();
    if (!find_addresses(start.map, machine.addresses, err) || !load_start_state(*start.program, *start.disc, err)) return false;
    own_words::start(start.settings.own_options);
    Region region;
    region_of((char)ld8(0x80000003), region);
    nand::clear();
    for (const char* folder : {"/tmp", "/shared2/sys", "/title/00000001/00000002/data"}) nand::add_folder(folder);
    char data[64];
    snprintf(data, sizeof data, "/title/00010000/%08x/data", ld32(0x80000000));
    nand::add_folder(data);
    if (!start.settings.save_folder.empty()) {
        const uint32_t id = ld32(0x80000000);  // R8PE, R8PP, R8PJ or R8PK
        const std::string name = {(char)(id >> 24), (char)(id >> 16), (char)(id >> 8), (char)id};
        if (!nand::keep_on_device(data, start.settings.save_folder + "/" + name, err)) return false;
    }
    nand::add("/shared2/sys/SYSCONF", make_sysconf(start.settings, region));
    nand::add("/title/00000001/00000002/data/setting.txt", make_setting_txt(region));
    return true;
}

void run(uint32_t entry) {
    start_first_thread(entry, [](Cpu* c) {
        c->msr = 0x3032;  // address translation and floating point on, interrupts off
        clock_start(c);
        set_handler(Event::Timer, [](Cpu* c, uint64_t) { timer_ran_out(c); });
        machine.peripherals.clock_start = g_start.settings.seconds;
        video_start(c, (uint32_t)(kTicksPerSecond * 1001 / (g_start.pictures * 1000)), g_start.component_cable);
        sound_start();
        graphics_start();
        remote_start();
        ios_start(g_start.disc, ld32(0x80000000));
    });
}

}  // namespace console
