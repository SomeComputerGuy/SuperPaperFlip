// SPDX-License-Identifier: MPL-2.0
// Runs the game without picture and sound, as fast as it goes: from an unpacked disc, interpreted or compiled. It keeps a
// log of everything that happens, which is the same for each run, and records the graphics commands. Not part of the app.
#include <algorithm>
#include <cinttypes>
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
#include <string>
#include <thread>

#include "fifo_writer.h"
#include "guest_map.h"
#include "gx/parser.h"
#include "gx/pipe.h"
#include "hardware.h"
#include "recomp/build_code.h"
#include "recomp/interpreter.h"
#include "recomp/loader.h"
#include "recomp/missed.h"
#include "recomp/wii_program.h"
#include "runtime.h"
#include "system/devices.h"
#include "system/system.h"
#include "system/trace.h"

namespace {

[[noreturn]] void usage() {
    fputs("headless <disc folder> <map> [options]\n"
          "  --code <folder>            compiled code, made there if it is missing (default: interpreted)\n"
          "  --interpret                interprets all the same; with the functions that runs with that code found missing\n"
          "  --fields <n>               stops after n television fields (default 2000)\n"
          "  --rate <n>                 60 or 120 of them in a second\n"
          "  --log <file>               everything that happens, with its time\n"
          "  --watch <name>             a number of the game (in the map): its changes go to the log and the output\n"
          "  --memory <file>            the console's memory at the end\n"
          "  --press <n>                holds A in 3 of n readings of the remote\n"
          "  --record <file> <n> <m>    m pictures from picture n on, for gx_replay\n",
          stderr);
    exit(2);
}

wii::Bytes read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

uint32_t g_last_field = 2000;
FILE* g_log = nullptr;
std::string g_memory_file;
std::map<std::string, uint64_t> g_counts;
struct Watched { std::string name; uint32_t address, value; };
std::vector<Watched> g_watched;
uint32_t g_press_every = 0, g_readings = 0;

struct {
    std::string file;
    uint32_t from = 0, count = 0;
    std::unique_ptr<FifoWriter> writer;
} g_record;
uint32_t g_pictures = 0;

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

[[noreturn]] void finish(int status) {
    printf("fields %u, pictures %u\n", console::machine.video.fields, g_pictures);
    for (const auto& [what, n] : g_counts) printf("  %s: %" PRIu64 "\n", what.c_str(), n);
    for (const std::string& f : console::nand::names()) printf("  file %s\n", f.c_str());
    print_threads();
    if (!g_memory_file.empty()) {
        std::ofstream file(g_memory_file, std::ios::binary);
        file.write((const char*)ppc_ptr(guestmap::kTextBase), guestmap::kTextSize);
        file.write((const char*)ppc_ptr(guestmap::kMem2Base), guestmap::kMem2Size);
    }
    if (g_log) fclose(g_log);
    fflush(stdout);
    _Exit(status);
}

void note(uint64_t time, const char* what, uint32_t a, uint32_t b) {
    if (g_log) fprintf(g_log, "%" PRIu64 " %s %X %X\n", time, what, a, b);
    std::string name = what;
    if (name == "interrupt") name += " " + std::to_string(__builtin_ctz(a));
    g_counts[name]++;
}

void retrace(uint32_t fields) {
    for (Watched& w : g_watched) {
        const uint32_t v = ld32(w.address);
        if (v == w.value) continue;
        printf("field %u: %s %d\n", fields, w.name.c_str(), (int)v);
        if (g_log) fprintf(g_log, "field %u %s %X\n", fields, w.name.c_str(), v);
        w.value = v;
    }
    if (fields >= g_last_field) finish(0);
}

uint32_t buttons() {
    constexpr uint32_t kA = 0x100;
    return g_press_every && ++g_readings % g_press_every < 3 ? kA : 0;
}

gx::Memory graphics_memory() { return {ppc_ptr(guestmap::kTextBase), guestmap::kTextSize, ppc_ptr(guestmap::kMem2Base), guestmap::kMem2Size}; }

class Reports : public gx::Output {
    void action(const gx::Registers&, uint8_t reg, uint32_t value, uint64_t) override {
        if (reg == gx::bp::kDrawDone && (value & 2)) console::graphics_signal(console::kDrawn);
        if (reg == gx::bp::kToken) console::graphics_signal(value & 0xFFFF);
        if (reg == gx::bp::kTokenInterrupt) console::graphics_signal((value & 0xFFFF) | console::kWithInterrupt);
        if (reg == gx::bp::kCopy && (value & 0x4000)) picture_ = true;
    }

public:
    bool picture_ = false;  // copied to the display
};
Reports g_reports;
gx::Parser g_parser(graphics_memory(), g_reports);

void commands(const uint8_t* data, size_t size) {
    // line by line, so that a picture ends close to its copy
    for (size_t at = 0; at < size; at += 32) {
        const size_t n = std::min<size_t>(32, size - at);
        if (!g_parser.feed(data + at, n)) fatal("graphics commands: %s", g_parser.error().c_str());
        if (g_record.writer) g_record.writer->commands(data + at, n);
        if (!g_reports.picture_ || g_parser.unfinished()) continue;
        g_reports.picture_ = false;
        g_pictures++;
        if (g_record.writer) {
            g_record.writer->end_frame();
            if (g_record.writer->frames() == g_record.count) {
                const bool saved = g_record.writer->save(g_record.file);
                printf("%s %s\n", saved ? "recorded" : "cannot write", g_record.file.c_str());
                g_record.writer.reset();
            }
        } else if (g_record.count && g_pictures == g_record.from) {
            g_record.writer = std::make_unique<FifoWriter>(g_parser.registers(), graphics_memory());
        }
    }
}

gx::Pipe g_pipe(commands, ppc_ptr(guestmap::kTextBase));

// for the interpreter: where functions start, which is where threads may change (interpreter.h)
void mark_functions(const recomp::Program& program) {
    for (uint32_t at : program.entries) g_ppc_text_table[(at - guestmap::kTextBase) / 4] = ppc_dispatch;
    for (uint32_t at : recomp::missed().functions) g_ppc_text_table[(at - guestmap::kTextBase) / 4] = ppc_dispatch;
}

int run(int argc, char** argv) {
    if (argc < 3) usage();
    std::string code, error, folder = argv[1];
    bool interpret = false;
    std::vector<std::string> watched;
    console::Start start{};
    for (int i = 3; i < argc; i++) {
        const std::string option = argv[i];
        const auto next = [&] { return ++i < argc ? argv[i] : (usage(), nullptr); };
        if (option == "--code") code = next();
        else if (option == "--interpret") interpret = true;
        else if (option == "--fields") g_last_field = (uint32_t)atoi(next());
        else if (option == "--rate") start.pictures = (uint32_t)atoi(next());
        else if (option == "--log") { if (!(g_log = fopen(next(), "w"))) usage(); }
        else if (option == "--watch") watched.push_back(next());
        else if (option == "--memory") g_memory_file = next();
        else if (option == "--press") g_press_every = (uint32_t)atoi(next());
        else if (option == "--record") g_record.file = next(), g_record.from = (uint32_t)atoi(next()), g_record.count = (uint32_t)atoi(next());
        else usage();
    }
    if (start.pictures != 60 && start.pictures != 120) usage();

    const auto disc = disc::open_folder(folder, error);
    const wii::Bytes dol = read_file(folder + "/sys/main.dol"), packed = read_file(folder + "/files/rel/relF.bin"), map = read_file(argv[2]);
    recomp::Program program;
    wii::Bytes unpacked;
    wii::Module module;
    console::Map names;
    if (!disc || !wii::load_program(dol, packed, program, error) || !wii::unpack_lz(packed, unpacked, error) ||
        !wii::link_module(unpacked, guestmap::kModuleBase, guestmap::kModuleBase + guestmap::kModuleSize, module, error) || !console::read_map({map.begin(), map.end()}, names, error))
        fatal("%s", error.c_str());
    const std::string id = program.sha256;
    recomp::Source source{folder, id, [&](recomp::Program& p, std::string& e) { return wii::load_program(dol, packed, p, e) && p.discover(e); }, console::find_natives(names)};
    if (!mem::init()) fatal("the console's memory cannot be set up");
    if (interpret && !code.empty()) recomp::read_missed(code, id);
    if (code.empty() || interpret) {
        recomp::g_interpret_all = true;
        recomp::set_natives(source.natives);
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

    for (const std::string& name : watched) {
        if (!names.count(name)) fatal("the map has no %s", name.c_str());
        g_watched.push_back({name, names[name], 0});
    }
    hardware::connect(&g_pipe);
    console::set_module(std::move(module));
    console::g_trace = note, console::g_on_retrace = retrace, console::g_buttons = buttons;
    start.disc = disc.get(), start.program = &program, start.map = names;
    if (!console::prepare(start, error)) fatal("%s", error.c_str());
    console::run(program.entry);
    for (;;) std::this_thread::sleep_for(std::chrono::hours(1));  // finish() ends the program
}

}  // namespace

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

int main(int argc, char** argv) { return run(argc, argv); }
