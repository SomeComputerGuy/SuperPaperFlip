// SPDX-License-Identifier: MPL-2.0
#include "state.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>

#include "../guest_map.h"
#include "../hardware.h"
#include "../runtime.h"
#include "aside.h"
#include "devices.h"
#include "interrupts.h"
#include "ios.h"
#include "machine.h"
#include "own_words.h"
#include "rate.h"
#include "threads.h"

namespace console {

const MemoryRange kStateMemory[3] = {
    {guestmap::kTextBase, guestmap::kTextSize}, {guestmap::kMem2Base, guestmap::kMem2Size}, {guestmap::kLockedCache, guestmap::kLockedCacheSize}};

GraphicsPart g_graphics_part{};

namespace {

using Bytes = std::vector<uint8_t>;

struct Parts {
    std::unique_ptr<Machine> machine = std::make_unique<Machine>();
    gx::Pipe::State pipe;
    Bytes files, graphics, threads;
};

bool read(const Bytes& state, Parts& p) {
    size_t at = 0;
    const auto part = [&](void* to, size_t size) {
        uint32_t has = 0;
        if (state.size() - at < 4) return false;
        memcpy(&has, &state[at], 4);
        at += 4;
        if (has != size || state.size() - at < size) return false;
        if (size) memcpy(to, &state[at], size);
        at += size;
        return true;
    };
    const auto bytes = [&](Bytes& to) {
        uint32_t has = 0;
        if (state.size() - at < 4) return false;
        memcpy(&has, &state[at], 4);
        if (state.size() - at - 4 < has) return false;
        to.resize(has);
        return part(to.data(), has);
    };
    return part(p.machine.get(), sizeof(Machine)) && part(&p.pipe, sizeof p.pipe) && bytes(p.files) && bytes(p.graphics) && bytes(p.threads) && at == state.size() && counts_fit(*p.machine, p.pipe) && threads_fit(p.threads) && nand::files_fit(p.files) &&
           (!g_graphics_part.fits || g_graphics_part.fits(p.graphics));
}

}  // namespace

bool counts_fit(const Machine& m, const gx::Pipe::State& pipe) {
    const auto in_memory = [](uint64_t at, uint64_t size) {
        return (at >= guestmap::kTextBase && at + size <= guestmap::kTextBase + (uint64_t)guestmap::kTextSize) || (at >= guestmap::kMem2Base && at + size <= guestmap::kMem2Base + (uint64_t)guestmap::kMem2Size);
    };
    const IosState& ios = m.ios;
    return gx::Pipe::fits(pipe) && ios.reply_count <= std::size(ios.replies) && ios.waiting <= ios.reply_count &&
           std::all_of(ios.replies, ios.replies + ios.reply_count, [&](const IosState::Reply& r) { return !r.length || in_memory(r.target, r.length); }) &&
           std::ranges::all_of(ios.files, [](const IosState::File& f) { return memchr(f.path, 0, sizeof f.path) != nullptr; }) &&
           m.sound.later_count <= std::size(m.sound.later) && m.sound.mail_count <= std::size(m.sound.mails) && m.graphics.signal_count <= std::size(m.graphics.signals);
}

bool save_state(Cpu* c, uint32_t function, Bytes& out, std::string& why) {
    hardware::flush_pipe(c);
    Bytes threads, graphics;
    if (!save_threads(c, function, threads, why)) return false;
    if (g_graphics_part.save && !g_graphics_part.save(graphics, why)) return false;
    if (graphics_signals_wait()) return why = "a report of the graphics chip is on its way", false;
    out.clear();
    const auto part = [&](const void* data, size_t size) {
        const uint32_t n = (uint32_t)size;
        out.insert(out.end(), (const uint8_t*)&n, (const uint8_t*)&n + 4);
        out.insert(out.end(), (const uint8_t*)data, (const uint8_t*)data + size);
    };
    const Bytes files = nand::save_files();
    part(&machine, sizeof machine), part(&hardware::pipe().state(), sizeof(gx::Pipe::State)), part(files.data(), files.size()), part(graphics.data(), graphics.size()), part(threads.data(), threads.size());
    return true;
}

bool state_fits(const Bytes& state, std::string& why) {
    Parts p;
    if (!read(state, p)) return why = "it is damaged or from another version of the app", false;
    if (memcmp(&p.machine->addresses, &machine.addresses, sizeof machine.addresses)) return why = "it is from another version of the game", false;
    return true;
}

void load_state(const Bytes& state, void (*memory)()) {
    // load_threads() leaves by a jump: what this function has made ends before
    static Bytes threads;
    {
        Parts p;
        if (!read(state, p)) fatal("a state that does not fit is loaded");
        aside::no_more();
        if (g_graphics_part.load) g_graphics_part.load(p.graphics, memory);
        else memory();
        own_words::state_loaded();
        graphics_loaded();
        machine = *p.machine;
        hardware::pipe().set_state(p.pipe);
        nand::load_files(p.files);
        threads = std::move(p.threads);
    }
    interrupts_loaded();
    rate::state_loaded();
    ios_loaded();
    load_threads(threads);
}

}  // namespace console
