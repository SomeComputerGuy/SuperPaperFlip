// SPDX-License-Identifier: MPL-2.0
// Runs the game without picture and sound, as fast as it goes: from a disc image or an unpacked disc, interpreted or
// compiled. It plays recorded input, keeps a log of everything that happens, which is the same for each run, and records
// the graphics commands. As `live` it also draws, with the app's graphics thread and renderer, but without a window.
// Not part of the app.
#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <charconv>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "disc/image.h"
#include "drawn_again.h"
#include "fifo_writer.h"
#include "gx/bounding_box.h"
#include "gx/hash.h"
#include "guest_map.h"
#include "gx/parser.h"
#include "gx/pipe.h"
#include "hardware.h"
#include "hud/page.h"
#include "hud/plan.h"
#include "input/recording.h"
#include "recomp/build_code.h"
#include "recomp/interpreter.h"
#include "recomp/loader.h"
#include "recomp/missed.h"
#include "recomp/wii_program.h"
#include "runtime.h"
#include "system/devices.h"
#include "system/captions.h"
#include "system/mods.h"
#include "system/rate.h"
#include "system/scenes.h"
#include "system/state.h"
#include "system/state_file.h"
#include "system/system.h"
#include "system/threads.h"
#include "system/trace.h"
#ifdef HEADLESS_DRAWS
#include <atomic>
#include <random>

#include "best_settings.h"
#include "live.h"
#include "states.h"
#include "vk/vk_window.h"
#include "without_window.h"
#endif

namespace {

[[noreturn]] void usage() {
    fputs("headless <disc folder or image> <map> [options]\n"
          "  --code <folder>            compiled code, made there if it is missing (default: interpreted)\n"
          "  --interpret                interprets all the same; with the functions that runs with that code found missing\n"
          "  --changed                  the program with our changes, as the app runs it (natives.h, mods.h)\n"
          "  --items                    at the end: the items of \"Give me an item\" and how many the player has\n"
          "  --title <n>                with --changed: goes back to the title at field n\n"
          "  --option <name=value@n>    with --changed: a setting of the player (mods.cpp), from field n on; without @n from the start\n"
          "  --fields <n>               stops after n television fields (default 2000)\n"
          "  --rate <n>                 60 or 120 of them in a second\n"
          "  --log <file>               everything that happens, with its time\n"
          "  --watch <name>             a number of the game (in the map): its changes go to the log and the output\n"
          "  --memory <file>            the console's memory at the end\n"
          "  --text <name>              the same for a text of the game\n"
          "  --state <n> <m>            takes a state at field n and loads it at field m; the same number: at once; 0: not\n"
          "  --state-file <file>        keeps it there instead of in memory\n"
          "  --state-at <name>          takes it at the start of this function of the map\n"
          "  --without <name>           this function stays the game's own\n"
          "  --state-again              takes another one as soon as the first is loaded, and loads it, too\n"
          "  --hud                      what a second screen knows of the game (hud/state.h) and what it shows (hud/plan.h, hud/page.h): each change\n"
          "  --touch <n>:<button>       at field n that button of its page is touched; pieces: all that is on the page is written; spoilers0 to 2: that option, and the HP of bosses\n"
          "  --place <name> <n>         three numbers with a point, each n fields: where something is\n"
          "  --drawn-again <n>          with --changed: whether each n-th picture between two steps (rate.h) has changed anything\n"
          "  --sums <file> <n>          a sum of the whole memory at each n-th field; the time the storage takes doesn't count\n"
          "  --input <file>             what the player does (input/recording.h)\n"
          "  --write-input <file>       what the game got of it, step by step\n"
          "  --sound <file>             what the console plays, as WAV\n"
          "  --press <n>                holds 2 in 3 of n readings of the remote\n"
          "  --saves <folder>           keeps the save files there\n"
          "  --language <n>             the console's (system/settings.h; default: the disc's region's, as in the app)\n"
          "  --own-options              with --changed: \"+\" is the app's own button, and \"-\" opens the game's menu\n"
          "  --record <file> <n> <m>    m pictures from picture n on, for gx_replay; for Dolphin with --changed --option scene_end=0\n"
          "  --pictures <folder> <n,n>  the first picture after each of these fields: <folder>/<field>.dff\n"
#ifdef HEADLESS_DRAWS
          "  as well as <folder>/<field>.png, as it was drawn; with --record <file>.<number>.png for each picture\n"
          "  --pause-saves              pauses in the middle of each save of the game: it has to be finished, and then nothing moves\n"
          "  --slots <folder> <n> <m>   as the app does it: saves in slot 1 at field n, while the game is paused, and loads it at\n"
          "                             field m; n 0: the game waits at its start and goes on from the newest state\n"
          "  --slot <n>                 another one than slot 1 for that; 9 is the player's shortcut\n"
          "  --size <w> <h>             of the pictures, default 608 480\n"
          "  --wide <x> <y>             how much more is seen than the game's own picture has\n"
          "  --paced                    not faster than the console\n"
          "  --set <name=value>         res_lines or one of the looks (looks.h)\n"
          "  --best <n> <what>          pauses at field n and looks for the best settings there; what: all; or in the middle of it\n"
          "                             stop, go (the game goes on), load (the state of --slots) or close (the app ends)\n"
          "  --best-saves               and saves in the slot when it is over, before the game goes on\n"
          "  --shaders <which>          general or fast, only these (gx_replay)\n"
          "  --delay <ms>               the graphics thread waits up to so long before it goes on, at random\n"
#endif
          ,
          stderr);
    exit(2);
}

// a number and nothing else
template <class T> T whole(const std::string& text) {
    T n = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), n);
    if (error != std::errc() || end != text.data() + text.size()) usage();
    return n;
}

wii::Bytes read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

uint32_t g_last_field = 2000, g_title_at = 0;
FILE *g_log = nullptr, *g_sums = nullptr;
uint32_t g_sums_each = 1;
std::string g_memory_file;
bool g_list_items = false;
std::map<std::string, uint64_t> g_counts;
struct Watched { std::string name; uint32_t address, value; bool text; uint32_t each; std::string last; };
std::vector<Watched> g_watched;
std::multimap<uint32_t, std::pair<std::string, int>> g_options;  // by field
uint32_t g_press_every = 0, g_readings = 0;
struct { FILE* file = nullptr; uint32_t rate = 32000, bytes = 0; } g_sound;
input::Recording g_input;
std::unique_ptr<input::Recorder> g_input_log;

struct {
    std::string file;
    uint32_t from = 0, count = 0;
    std::unique_ptr<FifoWriter> writer;
} g_record;
struct {
    std::string folder;
    std::set<uint32_t> fields;
    uint32_t next = 0;  // the field whose picture comes next
} g_single;
uint32_t g_pictures = 0;

void end_sound() {
    const uint32_t header[] = {0x46464952, 36 + g_sound.bytes, 0x45564157, 0x20746D66, 16, 2 << 16 | 1, g_sound.rate, g_sound.rate * 4, 16 << 16 | 4, 0x61746164, g_sound.bytes};
    fseek(g_sound.file, 0, SEEK_SET);
    fwrite(header, sizeof header, 1, g_sound.file);
    fclose(g_sound.file);
}

void keep_sound(const int16_t* pairs, uint32_t count, uint32_t rate) {
    if (!g_sound.bytes) fseek(g_sound.file, 44, SEEK_SET), g_sound.rate = rate;
    if (rate != g_sound.rate) fatal("the sound changes from %u to %u Hz", g_sound.rate, rate);
    fwrite(pairs, 4, count, g_sound.file);
    g_sound.bytes += count * 4;
}

// the game's threads: state, priority, and the addresses their calls return to (of the one that runs, from its last wait)
void print_threads() {
    constexpr uint32_t kFirstThread = 0x800000DC, kState = 0x2C8, kPriority = 0x2D0, kNext = 0x2FC;
    const auto memory = [](uint32_t a) { return a >= guestmap::kTextBase && a < guestmap::kMem2Base + guestmap::kMem2Size && !(a & 3); };
    for (uint32_t t = ld32(kFirstThread); memory(t); t = ld32(t + kNext)) {
        printf("  thread %08X%s: state %u, priority %u:", t, t == ld32(console::kCurrentThread) ? " (runs)" : "", ld16(t + kState), ld32(t + kPriority));
        uint32_t stack = ld32(t + 4);
        for (int i = 0; i < 12 && memory(stack) && memory(stack = ld32(stack)); i++) printf(" %08X", ld32(stack + 4));
        putchar('\n');
    }
}

gx::Memory graphics_memory() { return {ppc_ptr(guestmap::kTextBase), guestmap::kTextSize, ppc_ptr(guestmap::kMem2Base), guestmap::kMem2Size}; }
gx::BoundingBox g_box(graphics_memory());

#ifdef HEADLESS_DRAWS
// The pictures that are kept, by number, and where.
struct {
    std::mutex mutex;
    std::map<uint32_t, std::string> wanted;
    std::atomic<uint32_t> drawn{0};
    live::Options options{.paced = false, .width = 608, .height = 480};
    int delay = 0;
} g_live;

void keep_picture(gfx::GxRenderer& renderer) {
    const std::lock_guard<std::mutex> lock(g_live.mutex);
    if (const auto it = g_live.wanted.find(g_live.drawn + 1); it != g_live.wanted.end()) {
        const gfx::GxRenderer::Picture p = renderer.picture();
        gfx::dump_texture(p.image, it->second.c_str(), false, false, &p.part);
    }
    g_live.drawn++;
}

// the picture that comes `after` those that are complete now
void keep(uint32_t after, const std::string& file) {
    const std::lock_guard<std::mutex> lock(g_live.mutex);
    g_live.wanted[g_pictures + after] = file;
}

void wait_at_random() {
    static std::minstd_rand random{1};
    static auto next = std::chrono::steady_clock::now();
    if (std::chrono::steady_clock::now() < next) return;
    std::this_thread::sleep_for(std::chrono::microseconds(random() % (1000u * (unsigned)g_live.delay)));
    next = std::chrono::steady_clock::now() + std::chrono::microseconds(random() % 2000);
}
#endif

struct { bool on = false; hud::Addresses at; hud::Plan plan; std::unique_ptr<hud::LevelPage> page; std::string last, last_plan, last_map, last_page; std::multimap<uint32_t, std::string> touches; uint32_t taps = 0; bool pieces = false; std::vector<float> costs; } g_hud;

bool g_memory_there = false;  // the console's

[[noreturn]] void finish(int status) {
#ifdef HEADLESS_DRAWS
    if (!status) while (g_live.drawn < g_pictures) std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
    printf("fields %u, pictures %u, boxes that may be too large %u\n", console::machine.video.fields, g_pictures, g_box.unsure());
    for (const auto& [what, n] : g_counts) printf("  %s: %" PRIu64 "\n", what.c_str(), n);
    for (const std::string& f : console::nand::names()) printf("  file %s\n", f.c_str());
    if (g_memory_there) print_threads();
    if (g_list_items) for (const mods::Item& i : mods::items()) printf("item %u %s: %d\n", i.number, i.name.c_str(), i.held);
    if (auto& c = g_hud.costs; !c.empty()) {
        std::ranges::sort(c);
        float all = 0;
        for (float one : c) all += one;
        printf("  what the second screen reads takes in a step: %.1f microseconds, 1 in 10 more than %.1f, 1 in 100 more than %.1f, at most %.1f\n", all / (float)c.size(), c[c.size() * 9 / 10], c[c.size() * 99 / 100], c.back());
    }
    if (g_memory_there && !g_memory_file.empty()) {
        std::ofstream file(g_memory_file, std::ios::binary);
        file.write((const char*)ppc_ptr(guestmap::kTextBase), guestmap::kTextSize);
        file.write((const char*)ppc_ptr(guestmap::kMem2Base), guestmap::kMem2Size);
    }
    drawn_again::end();
    if (g_log) fclose(g_log);
    if (g_sums) fclose(g_sums);
    if (g_sound.file) end_sound();
    fflush(stdout);
    _Exit(status);
}

void note(uint64_t time, const char* what, uint32_t a, uint32_t b) {
    if (g_log) fprintf(g_log, "%" PRIu64 " %s %X %X\n", time, what, a, b);
    std::string name = what;
    if (name.starts_with("request ")) name = "request";
    if (name == "interrupt") name += " " + std::to_string(__builtin_ctz(a));
    g_counts[name]++;
}

void set_options(uint32_t fields) {
    for (; !g_options.empty() && g_options.begin()->first <= fields; g_options.erase(g_options.begin())) {
        const auto& [name, value] = g_options.begin()->second;
#ifdef HEADLESS_DRAWS
        if (live::set_look(name, value)) continue;
#endif
        if (!mods::set_option(name, value)) fatal("there is no option %s", name.c_str());
        printf("field %u: option %s %d\n", fields, name.c_str(), value);
    }
}

// A state taken at one field and loaded at another. The log goes on as it did the first time.
struct {
    uint32_t take = 0, load = 0;
    uint32_t function = 0;  // only at the start of this one; 0: any
    std::string file;      // where it is kept; empty: in memory
    uint64_t game = 0;
    bool loaded = false;
    bool again = false;  // once more, right after the first was loaded
    gx::Registers registers;
    std::string why;
    wii::Bytes memory, console;
    std::unique_ptr<console::StateFile> open;
} g_state;

extern gx::Parser g_parser;

void load_memory() {
    if (!g_state.file.empty()) {
        if (!g_state.open->load_memory()) fatal("the state cannot be read");
        g_state.open = nullptr;
        return;
    }
    const uint8_t* from = g_state.memory.data();
    for (const auto& [at, size] : console::kStateMemory) memcpy(ppc_ptr(at), from, size), from += size;
}

void take_state(Cpu* c, uint32_t function);

void load_state(Cpu* c, uint32_t) {
    hardware::flush_pipe(c);
    console::at_next_function(nullptr);
    const uint32_t at = std::exchange(g_state.load, 0);
    std::string why;
    const auto began = std::chrono::steady_clock::now();
    if (!g_state.file.empty()) {
        g_state.open = console::StateFile::open(g_state.file, g_state.game, why);
        if (!g_state.open) fatal("the state cannot be loaded: %s", why.c_str());
        g_state.console = g_state.open->state();
        printf("checked in %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    }
    if (!console::state_fits(g_state.console, why)) fatal("the state cannot be loaded: %s", why.c_str());
    printf("field %u: state loaded\n", console::machine.video.fields);
    if (g_log) fprintf(g_log, "state loaded\n");
    g_state.loaded = true;
    if (g_parser.unfinished()) printf("a command of %zu bytes was on its way\n", g_parser.unfinished());
    g_parser.load(gx::Registers(g_state.file.empty() ? g_state.registers : g_parser.registers()));  // the rest of a command that was on its way never comes
    if (std::exchange(g_state.again, false)) g_state.load = at, console::at_next_function(take_state);
    console::load_state(g_state.console, load_memory);
}

void take_state(Cpu* c, uint32_t function) {
    if (g_state.function && function != g_state.function) return;
    std::string why;
    static uint32_t refused = 0;
    if (!console::save_state(c, function, g_state.console, why)) {
        if (!refused++ || why != g_state.why) printf("field %u: no state yet: %s\n", console::machine.video.fields, why.c_str());
        g_state.why = why;
        return;
    }
    console::at_next_function(nullptr);
    g_state.take = 0;
    g_state.registers = g_parser.registers();
    if (g_state.file.empty()) {
        g_state.memory.clear();
        for (const auto& [at, size] : console::kStateMemory) g_state.memory.insert(g_state.memory.end(), ppc_ptr(at), ppc_ptr(at) + size);
    } else {
        const auto began = std::chrono::steady_clock::now();
        if (!console::write_state_file(g_state.file, g_state.game, {}, g_state.console)()) fatal("the state cannot be written");
        printf("written in %.0f ms, %llu bytes\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count(), (unsigned long long)std::filesystem::file_size(g_state.file));
    }
    printf("field %u: state taken at %08X after %u refusals, %zu bytes and the memory\n", console::machine.video.fields, function, refused, g_state.console.size());
    if (g_log) fprintf(g_log, "state taken\n");
    if (g_state.load && g_state.load <= console::machine.video.fields) load_state(c, function);
}

#ifdef HEADLESS_DRAWS
// The player's part, on a thread of its own.
struct {
    std::string folder;
    uint32_t save = 0, load = 0;
    int slot = 1;
} g_slots;

void wait_for(const char* what, const std::function<bool()>& done) {
    const auto began = std::chrono::steady_clock::now();
    while (!done()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    printf("slots: %s after %.0f ms, result %d\n", what, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count(), (int)states::last_result().result);
}

void go_on() {
    wait_for("waits at its start", states::waits_at_start);
    const int newest = states::newest();
    printf("slots: the newest is %d, %s\n", newest, states::slot(newest).place.c_str());
    if (!newest) return states::hold_start(false);
    states::load(newest);
    wait_for("loaded", [] { return states::last_result().number != 0; });
    if (states::last_result().result != states::Result::Loaded) states::hold_start(false);
}

struct {
    uint32_t field = 0;
    std::string what;
    bool saves = false;  // a state, right after it
    best_settings::Values now{{"res_lines", 0}, {"paper_shadows", 0}, {"smaa", 0}, {"fsr", 0}};
} g_best;

void find_best(uint32_t fields) {
    if (!g_best.field || fields != g_best.field) return;
    g_best.field = 0;
    live::pause(true);
    std::thread([] {
        const auto wait = [](int ms, const std::function<bool()>& done) {
            for (int i = 0; i < ms && !done(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return done();
        };
        const auto state = [] { return (int)best_settings::report().state; };
        const auto ended = [&] { return state() != (int)best_settings::State::Running; };
        if (!wait(5000, live::stands_still) || !best_settings::start(g_best.now)) fatal("best: the game does not stand still");
        const auto began = std::chrono::steady_clock::now();
        const auto say = [&](const char* what) { printf("best: %s after %.0f ms, state %d\n", what, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count(), state()); };
        if (g_best.what == "all") {
            wait(200000, ended);
            const best_settings::Report r = best_settings::report();
            say("over");
            for (const auto& [name, value] : r.values) printf("best: %s %d\n", name.c_str(), value);
        } else {
            wait(200000, [&] { return ended() || best_settings::report().percent > 21; });  // other settings than the player's
            say(ended() ? "ALREADY OVER" : "in the middle");
            if (g_best.what == "close") {
                live::stop();
                say("closed");
                fflush(stdout);
                _Exit(0);
            }
            if (g_best.what == "stop") best_settings::cancel();
            if (g_best.what == "go") live::pause(false);
            if (g_best.what == "load") states::load(g_slots.slot);
            wait(5000, ended);
            say("ended");
        }
        if (g_best.saves) {
            states::save(g_slots.slot);
            wait_for("all written", [] { return !states::working(); });
        }
        live::pause(false);
    }).detach();
}

bool g_pause_saves = false;
std::atomic<uint32_t> g_fields{0};

void pause_saves(uint32_t fields) {
    static std::atomic<bool> going{false};
    g_fields = fields;
    if (!g_pause_saves || !live::saving() || going.exchange(true)) return;
    live::pause(true);
    std::thread([fields] {
        for (int i = 0; i < 20000 && live::saving(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const uint32_t then = g_fields;
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        printf("paused in the save at field %u: %s after %u fields, then %s\n", fields, live::saving() ? "NOT FINISHED" : "finished", then - fields, g_fields == then ? "it stands still" : "IT GOES ON");
        live::pause(false);
        for (int i = 0; i < 20000 && live::saving(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        going = false;
    }).detach();
}

void use_slots(uint32_t fields) {
    if (fields == g_slots.save) {
        live::pause(true);
        std::thread([] {
            const unsigned before = states::last_result().number;
            states::save(g_slots.slot);
            wait_for("saved", [&] { return states::last_result().number != before; });
            wait_for("all written", [] { return !states::working(); });
            live::pause(false);
        }).detach();
    }
    if (g_slots.save && fields == g_slots.load) g_slots.load = 0, states::load(g_slots.slot);
}
#endif

// What a second screen would show. The text of what stays the same is not written again.
constexpr const char* kPages[] = {"none", "black", "title", "level"};

void follow_hud(uint32_t fields) {
#ifdef HEADLESS_DRAWS
    std::shared_ptr<const hud::Live> live;
    const hud::State s = hud::shown(live::drawn(), &live);
#else
    std::shared_ptr<const hud::Live> live;
    const hud::State s = hud::shown(0, &live);
#endif
    if (!s.steps) return;
    std::ostringstream now, plan;
    now << hud::name(s.moment) << " seq " << s.sequence << '.' << s.stage << " room " << s.room << " door " << s.door << " before " << s.before << " next " << s.next << " story " << s.story << (s.deep ? " 3D" : " 2D")
        << " hp " << s.hp << '/' << s.most_hp << " coins " << s.coins << " score " << s.score << '/' << s.next_score << " shown " << s.shown_hp << ' ' << s.shown_coins << ' ' << s.shown_score << " level " << s.level << " attack " << s.attack << " tokens " << s.tokens
        << " as " << (int)s.character << " of " << (int)s.characters << " pixl " << s.pixl << " of " << s.pixls << " effects " << s.effects << " menu " << s.menu << '.' << s.menu_page
        << (s.card ? " card" : "") << (s.held ? " held" : "") << " fade " << (s.fade.closed >= 1 ? "black" : s.fade.closed > 0 ? "dark" : "no") << '/' << (s.covered >= 1 ? "whole" : s.covered > 0 ? "part" : "no") << '/' << s.effect
        << " items";
    for (int16_t i : s.items) if (i) now << ' ' << i;
    now << " keys";
    for (int16_t i : s.key_items) if (i) now << ' ' << i;
    if (now.str() != g_hud.last) printf("field %u: state %s at %.0f %.0f %.0f\n", fields, (g_hud.last = now.str()).c_str(), s.place[0], s.place[1], s.place[2]);
    hud::Device d;
    d.second = d.front = d.level_page = true, d.phase = hud::Device::kPlaying;
    const hud::Plan& p = g_hud.plan = hud::next(g_hud.plan, d, s, 1001 / 60000.0f);
    plan << kPages[(int)p.page] << " room " << p.room << (p.black >= 1 ? " dark" : p.black > 0 ? " between" : " seen") << (p.dim > 0 ? " dim" : "");
    if (plan.str() != g_hud.last_plan) printf("field %u: shows %s\n", fields, (g_hud.last_plan = plan.str()).c_str());
    if (p.page != hud::Page::Level) return;
    hud::LevelPage& page = *g_hud.page;
    page.finish();
    const auto& pieces = page.show(p, s, live, 1240, 1080, 1001 / 60000.0f);
    if (const std::string map = page.map(); map != g_hud.last_map) printf("field %u: map %s\n", fields, (g_hud.last_map = map).c_str());
    if (const std::string now = page.describe(); now != g_hud.last_page) printf("field %u: page %s\n", fields, (g_hud.last_page = now).c_str());
    if (std::exchange(g_hud.pieces, false))
        for (const hud::Piece& one : pieces) printf("piece %d at %.0f %.0f %.0f %.0f alpha %.2f colour %06X which %d size %.0f align %d count %d%s\n", one.kind, one.x, one.y, one.w, one.h, one.alpha, one.colour, one.which, one.size, one.align, one.count, one.kind == hud::Piece::Text || one.kind == hud::Piece::Paragraph ? (" " + page.text(one.which)).c_str() : "");
    for (auto [i, end] = g_hud.touches.equal_range(fields); i != end; ++i) {
        float x = 0, y = 0;
        if (i->second == "pieces") { g_hud.pieces = true; continue; }
        if (i->second.starts_with("spoilers")) { page.choose({i->second.back() - '0', 0, true}); continue; }
        if (!page.find(i->second, x, y)) { printf("field %u: touch %s: not there\n", fields, i->second.c_str()); continue; }
        page.touch(hud::Finger::Down, x, y);
        const hud::Order order = page.touch(hud::Finger::Up, x, y);
        printf("field %u: touch %s: order %d value %d sound %d\n", fields, i->second.c_str(), order.what, order.value & 0xFFFF, order.sound);
        if (order.what == hud::Order::Switch) mods::set_option("switch", order.value);
        if (order.what == hud::Order::Refused) mods::set_option("refused", 1);
        if (order.what == hud::Order::GameMenu) g_hud.taps |= input::kMinus;
    }
}

void retrace(uint32_t fields) {
    if (g_sums && fields % g_sums_each == 0) {
        uint64_t sum = 0;
        for (const auto& [at, size] : console::kStateMemory) sum = sum * 31 + gx::quick_hash(ppc_ptr(at), size);
        fprintf(g_sums, "%u %016" PRIx64 "\n", fields, sum);
    }
    if (g_hud.on) follow_hud(fields);
#ifdef HEADLESS_DRAWS
    use_slots(fields);
    pause_saves(fields);
    find_best(fields);
#endif
    set_options(fields);
    if (g_title_at && fields == g_title_at) scenes::to_title();
#ifndef HEADLESS_DRAWS  // there live.cpp does it
    scenes::after_field();
#endif
    if (static bool fast = false; scenes::fast() != fast) printf("field %u: the scene runs %s\n", fields, (fast = !fast) ? "faster" : "as usual");
    static std::vector<std::string> heard;
    std::vector<std::string> hears;
    for (const captions::Caption& s : captions::now()) hears.push_back(std::string(1, "<->"[s.side + 1]) + s.text);
    for (const std::string& s : hears)
        if (std::ranges::find(heard, s) == heard.end()) printf("field %u: heard %s\n", fields, s.c_str());
    heard = std::move(hears);
    for (Watched& w : g_watched) {
        if (w.each) {
            if (fields % w.each == 0) printf("field %u: %s %.1f %.1f %.1f\n", fields, w.name.c_str(), ldf32(w.address), ldf32(w.address + 4), ldf32(w.address + 8));
            continue;
        }
        if (w.text) {
            const std::string text((const char*)ppc_ptr(w.address), strnlen((const char*)ppc_ptr(w.address), 64));
            if (text == w.last) continue;
            printf("field %u: %s %s\n", fields, w.name.c_str(), text.c_str());
            if (g_log) fprintf(g_log, "field %u %s %s\n", fields, w.name.c_str(), text.c_str());
            w.last = text;
            continue;
        }
        const uint32_t v = ld32(w.address);
        if (v == w.value) continue;
        printf("field %u: %s %d\n", fields, w.name.c_str(), (int)v);
        if (g_log) fprintf(g_log, "field %u %s %X\n", fields, w.name.c_str(), v);
        w.value = v;
    }
    if (g_single.fields.erase(fields)) g_single.next = fields;
    if (g_state.take && fields >= g_state.take) console::at_next_function(take_state);
    else if (g_state.load && fields >= g_state.load) console::at_next_function(load_state);
    if (fields >= g_last_field) finish(0);
}

input::Remote player(uint64_t time) {
    if (std::exchange(g_state.loaded, false)) g_input.go_to(time - console::machine.video.field_ticks);  // where the reading before was
    input::Remote remote = g_input.at(time);
    remote.buttons |= std::exchange(g_hud.taps, 0);
    if (g_press_every && ++g_readings % g_press_every < 3) remote.buttons |= input::kTwo;
    if (g_input_log) g_input_log->add(time, remote);
    return scenes::read(remote);
}

class Reports : public gx::Output {
    void draw(const gx::Registers& r, const gx::Draw& d) override { g_box.draw(r, d); }
    void aside(bool begins) override {
        if (begins) box_before_ = g_box.state();
        else g_box.set_state(box_before_);
    }
    void action(const gx::Registers& r, uint8_t reg, uint32_t value, uint64_t) override {
        g_box.action(r, reg, value);
        if (reg == gx::bp::kCopy && (value & 0x4000)) picture_ = true;
        if (reg == gx::bp::kDrawDone || reg == gx::bp::kToken || reg == gx::bp::kTokenInterrupt) signal_ = true;
#ifndef HEADLESS_DRAWS  // there the graphics thread does it
        const gx::BoundingBox::Box b = g_box.box();
        const console::DrawnBox box{b.left, b.right, b.top, b.bottom};
        if (reg == gx::bp::kDrawDone && (value & 2)) console::graphics_signal(console::kDrawn, box);
        if (reg == gx::bp::kToken) console::graphics_signal(value & 0xFFFF, box);
        if (reg == gx::bp::kTokenInterrupt) console::graphics_signal((value & 0xFFFF) | console::kWithInterrupt, box);
#endif
    }

public:
    gx::BoundingBox::State box_before_{};
    bool picture_ = false;  // copied to the display
    bool signal_ = false;   // told the game that it is here
};
Reports g_reports;
gx::Parser g_parser(graphics_memory(), g_reports);

void commands(const uint8_t* data, size_t size) {
    // line by line, so that a picture ends close to its copy
    for (size_t at = 0; at < size; at += 32) {
        const size_t n = std::min<size_t>(32, size - at);
        if (!g_parser.feed(data + at, n)) fatal("graphics commands: %s", g_parser.error().c_str());
        if (g_record.writer) g_record.writer->commands(data + at, n);
        if (std::exchange(g_reports.signal_, false) && g_record.writer) g_record.writer->sync();
        if (!g_reports.picture_ || g_parser.unfinished()) continue;
        g_reports.picture_ = false;
        g_pictures++;
        if (g_record.writer) {
            g_record.writer->end_frame();
            if (g_record.writer->frames() == g_record.count) {
                const bool saved = g_record.writer->save(g_record.file);
                printf("%s %s\n", saved ? "recorded" : "cannot write", g_record.file.c_str());
                g_record.writer.reset(), g_record.count = 0;
            }
        }
        if (!g_record.writer && g_single.next) {
            g_record.file = g_single.folder + "/" + std::to_string(g_single.next) + ".dff", g_record.count = 1, g_single.next = 0;
#ifdef HEADLESS_DRAWS
            keep(1, g_record.file.substr(0, g_record.file.size() - 4) + ".png");
#endif
            g_record.writer = std::make_unique<FifoWriter>(g_parser.registers(), graphics_memory());
        } else if (!g_record.writer && g_record.count && g_pictures == g_record.from) {
#ifdef HEADLESS_DRAWS
            for (uint32_t i = 0; i < g_record.count; i++) keep(1 + i, g_record.file + "." + std::to_string(i) + ".png");
#endif
            g_record.writer = std::make_unique<FifoWriter>(g_parser.registers(), graphics_memory());
        }
    }
}

[[maybe_unused]] gx::Pipe g_pipe(commands, ppc_ptr(guestmap::kTextBase));

void (*g_written_before)(uint32_t address, uint32_t size) = nullptr;
void note_written(uint32_t address, uint32_t size) {
    if (g_record.writer) g_record.writer->written(address, size);
    if (g_written_before) g_written_before(address, size);
}

// for the interpreter: where functions start, which is where threads may change (interpreter.h)
void mark_functions(const recomp::Program& program) {
    for (uint32_t at : program.entries) g_ppc_text_table[(at - guestmap::kTextBase) / 4] = ppc_dispatch;
}

int run(int argc, char** argv) {
    if (argc < 3) usage();
    std::string code, error, folder = argv[1];
    bool interpret = false, changed = false;
    int language = -1;
    std::string state_at;
    std::vector<std::string> without;
    std::vector<Watched> watched;
    wii::Bytes text;
    console::Start start{};
    for (int i = 3; i < argc; i++) {
        const std::string option = argv[i];
        const auto next = [&] { return ++i < argc ? argv[i] : (usage(), nullptr); };
        if (option == "--code") code = next();
        else if (option == "--interpret") interpret = true;
        else if (option == "--changed") changed = true;
        else if (option == "--fields") g_last_field = whole<uint32_t>(next());
        else if (option == "--rate") start.pictures = whole<uint32_t>(next());
        else if (option == "--log") { if (!(g_log = fopen(next(), "w"))) usage(); }
        else if (option == "--watch") watched.push_back({next(), 0, 0, false, 0, ""});
        else if (option == "--text") watched.push_back({next(), 0, 0, true, 0, ""});
        else if (option == "--place") watched.push_back({next(), 0, 0, false, std::max(1u, whole<uint32_t>(next())), ""});
        else if (option == "--option") {
            const std::string given = next();
            const size_t is = given.find('='), at = given.find('@', is);
            if (is == given.npos) usage();
            g_options.insert({at == given.npos ? 0 : whole<uint32_t>(given.substr(at + 1)), {given.substr(0, is), whole<int>(given.substr(is + 1, at == given.npos ? at : at - is - 1))}});
        }
        else if (option == "--input") { text = read_file(next()); if (!g_input.read({text.begin(), text.end()}, error)) fatal("%s", error.c_str()); }
        else if (option == "--write-input") { FILE* f = fopen(next(), "w"); if (!f) usage(); g_input_log = std::make_unique<input::Recorder>(f); }
        else if (option == "--hud") g_hud.on = true;
        else if (option == "--touch") {  // FIELD:BUTTON of the second screen's page, or FIELD:pieces, FIELD:spoilers0 to 2
            const std::string given = next();
            g_hud.touches.insert({whole<uint32_t>(given.substr(0, given.find(':'))), given.substr(given.find(':') + 1)});
        }
        else if (option == "--own-options") start.settings.own_options = true;
        else if (option == "--language") language = whole<int>(next());
        else if (option == "--saves") start.settings.save_folder = next();
        else if (option == "--memory") g_memory_file = next();
        else if (option == "--drawn-again") drawn_again::begin(std::max(1u, whole<uint32_t>(next())));
        else if (option == "--sums") { if (!(g_sums = fopen(next(), "w"))) usage(); g_sums_each = std::max(1u, whole<uint32_t>(next())); }
        else if (option == "--items") g_list_items = true;
        else if (option == "--sound") { if (!(g_sound.file = fopen(next(), "wb"))) usage(); console::g_on_sound = keep_sound; }
        else if (option == "--state") g_state.take = whole<uint32_t>(next()), g_state.load = whole<uint32_t>(next());
        else if (option == "--title") g_title_at = whole<uint32_t>(next());
        else if (option == "--state-again") g_state.again = true;
        else if (option == "--state-file") g_state.file = next();
        else if (option == "--state-at") state_at = next();
        else if (option == "--without") without.push_back(next());
        else if (option == "--press") g_press_every = whole<uint32_t>(next());
        else if (option == "--record") g_record.file = next(), g_record.from = whole<uint32_t>(next()), g_record.count = whole<uint32_t>(next());
        else if (option == "--pictures") {
            g_single.folder = next();
            std::istringstream fields(next());
            for (std::string f; std::getline(fields, f, ',');) g_single.fields.insert(whole<uint32_t>(f));
            std::filesystem::create_directories(g_single.folder);
        }
#ifdef HEADLESS_DRAWS
        else if (option == "--size") g_live.options.width = whole<int>(next()), g_live.options.height = whole<int>(next());
        else if (option == "--wide") g_live.options.wide.x = std::strtof(next(), nullptr), g_live.options.wide.y = std::strtof(next(), nullptr);
        else if (option == "--slots") g_slots.folder = next(), g_slots.save = whole<uint32_t>(next()), g_slots.load = whole<uint32_t>(next());
        else if (option == "--slot") g_slots.slot = whole<int>(next());
        else if (option == "--best") g_best.field = whole<uint32_t>(next()), g_best.what = next();
        else if (option == "--best-saves") g_best.saves = true;
        else if (option == "--set") {
            const std::string given = next(), name = given.substr(0, given.find('='));
            const int value = whole<int>(given.substr(std::min(name.size() + 1, given.size())));
            if (name == "res_lines") live::set_lines(value);
            else if (name == "dyn_res") gfx::set_dynamic_resolution_min(value ? 0.75f : 0);
            else if (!live::set_look(name, value)) usage();
            if (g_best.now.contains(name)) g_best.now[name] = value;
        }
        else if (option == "--pause-saves") g_pause_saves = true;
        else if (option == "--paced") g_live.options.paced = true;
        else if (option == "--shaders") g_live.options.shaders = std::string(next()) == "general" ? gfx::GxPipelines::Shaders::General : gfx::GxPipelines::Shaders::Fast;
        else if (option == "--delay") g_live.delay = whole<int>(next());
#endif
        else usage();
    }
    if (start.pictures != 60 && start.pictures != 120) usage();
    if (!g_options.empty() && !changed) usage();
    set_options(0);

    std::unique_ptr<disc::Partition> disc;
    if (std::filesystem::exists(folder + "/sys/boot.bin")) disc = disc::open_folder(folder, error);
    else if (const auto image = disc::Image::open(folder, error)) disc = image->partition(error);
    const wii::Bytes map = read_file(argv[2]);
    wii::Bytes dol, packed;
    if (disc && (!disc->file("/main.dol", dol) || !disc->file("rel/relF.bin", packed))) fatal("the disc has no program");
    if (disc) {
        uint8_t id[4] = {};
        disc->read(0, sizeof id, id);
        console::Region region;
        if (!console::region_of((char)id[3], region)) fatal("the disc is of no known region");
        start.settings.language = language < 0 ? console::default_language(region) : (uint8_t)language;
    }
    recomp::Program program;
    wii::Bytes unpacked;
    wii::Module module;
    console::Map names;
    if (!disc || !wii::load_program(dol, packed, program, error) || !wii::unpack_lz(packed, unpacked, error) ||
        !wii::link_module(unpacked, guestmap::kModuleBase, guestmap::kModuleBase + guestmap::kModuleSize, module, error) || !console::read_map({map.begin(), map.end()}, names, error))
        fatal("%s", error.c_str());
    const std::string id = program.sha256;
    g_state.game = std::stoull(id.substr(0, 16), nullptr, 16);
    const recomp::CodePatch changes = changed ? console::changes(names, start.settings.own_options) : recomp::CodePatch();
    if (changed) recomp::set_code_patch(&changes), program.change(changes);
    recomp::Source source{folder, id, [&](recomp::Program& p, std::string& e) { return wii::load_program(dol, packed, p, e) && p.discover(e); }, console::find_natives(names), {}};
    for (const std::string& w : without)
        if (!names.contains(w) || std::ranges::none_of(source.natives, [&](const auto& n) { return n.address == names[w]; })) fatal("%s is no function of ours", w.c_str());
    if (!state_at.empty() && !names.contains(state_at)) fatal("the map has no %s", state_at.c_str());
    std::erase_if(source.natives, [&](const auto& n) { return std::ranges::any_of(without, [&](const std::string& w) { return names.at(w) == n.address; }); });
    if (!state_at.empty()) g_state.function = names.at(state_at);
    if (changed && (!mods::find_sites(program, names, source.sites, error) || !rate::find_sites(program, source.sites, error))) fatal("%s", error.c_str());
    if (console::Map all; g_hud.on && (!console::map_of(id, all) || !hud::find(program, all, g_hud.at, error))) fatal("%s", error.c_str());
    if (g_hud.on)
        g_hud.page = std::make_unique<hud::LevelPage>(hud::LevelPage::From{[&disc] { return art::read_signs(*disc); }, art::read_icons(std::shared_ptr<disc::Partition>(std::shared_ptr<void>(), disc.get())), mods::message,
            [](int item) { return mods::item_name((uint32_t)item); }, [](int item) { return mods::item_icon((uint32_t)item); }, [&disc](const std::string& path, std::vector<uint8_t>& out) { return disc->file(path, out); },
            [&disc](const std::string& name) { return art::figure_sign(*disc, name, "", art::kSignTall); }}), g_hud.page->finish();
    if (!mem::init()) fatal("the console's memory cannot be set up");
    g_memory_there = true;
    if (interpret && !code.empty()) recomp::read_missed(code, id);
    if (code.empty() || interpret) {
        recomp::g_interpret_all = true;
        recomp::set_natives(source.natives), recomp::set_sites(source.sites);
        recomp::Program complete;
        if (!source.load(complete, error)) fatal("%s", error.c_str());
        mark_functions(complete);
    } else {
        std::filesystem::create_directories(code);
        const std::string key = recomp::code_cache_key(source, code);
        if (!recomp::code_cache_ready(code, key)) {
            recomp::begin_code_cache(code);
            std::vector<std::string> objects;
            error = recomp::compile_code(source, code, objects);
            if (!error.empty() || !recomp::finish_code_cache(code, key, objects, error)) fatal("%s", error.c_str());
        }
        if (!recomp::load_game_code(source, code, error)) fatal("%s", error.c_str());
        mem::index_functions();
    }

    for (Watched& w : watched) {
        if (!names.count(w.name)) fatal("the map has no %s", w.name.c_str());
        w.address = names[w.name];
        g_watched.push_back(w);
    }
#ifdef HEADLESS_DRAWS
    if (g_live.delay > 0) g_live.options.delay = wait_at_random;
    g_live.options.commands = commands, g_live.options.drawn = keep_picture;
    g_live.options.loaded = [] {
        g_parser.load(gx::Registers(g_parser.registers())), hud::forget();
        if (g_log) fprintf(g_log, "state loaded\n");
        g_state.loaded = true;
    };
    live::connect(g_live.options);
    if (!g_slots.folder.empty()) {
        states::open(g_slots.folder, g_state.game, names.count("mapName") ? names["mapName"] : 0);
        if (!g_slots.save) states::hold_start(true), std::thread(go_on).detach();
    }
    static const auto live_retrace = console::g_on_retrace;
    console::g_on_retrace = [](uint32_t fields) { live_retrace(fields), retrace(fields); };
#else
    hardware::connect(&g_pipe);
    console::g_on_retrace = retrace;
#endif
    g_written_before = console::g_cache_written, console::g_cache_written = note_written;
    console::set_module(std::move(module));
    console::g_trace = note, console::g_player = player;
#ifdef HEADLESS_DRAWS
    if (g_hud.on) hud::connect(g_hud.at, live::sent);
#else
    if (g_hud.on) hud::connect(g_hud.at, nullptr);
#endif
    if (g_hud.on) {
        hud::watch(true);
        static const auto read = console::g_on_step;
        console::g_on_step = [] {
            const auto from = std::chrono::steady_clock::now();
            read();
            g_hud.costs.push_back(std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - from).count());
        };
    }
    start.disc = disc.get(), start.program = &program, start.map = names;
    if (!console::prepare(start, error)) fatal("%s", error.c_str());
    console::nand::take_the_same_time();
#ifdef HEADLESS_DRAWS
    gfx::init();
    console::run(program.entry);
    live::run_graphics();
#else
    console::run(program.entry);
#endif
    for (;;) std::this_thread::sleep_for(std::chrono::hours(1));  // finish() ends the program
}

}  // namespace

#ifndef HEADLESS_DRAWS  // that one has the app's (core.cpp)
void log_msg(const char* format, ...) {
    va_list a;
    va_start(a, format);
    vfprintf(stderr, format, a);
    va_end(a);
    fputc('\n', stderr);
}
void fatal(const char* format, ...) {
    static std::mutex once;
    once.lock();
    va_list a;
    va_start(a, format);
    vprintf(format, a);
    va_end(a);
    putchar('\n');
    finish(1);
}

extern "C" void hle_unimplemented(Cpu*, const char* lib, const char* name) { fatal("the game calls %s %s, which does not exist", lib, name); }
#endif

int main(int argc, char** argv) { return run(argc, argv); }
