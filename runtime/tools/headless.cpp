// SPDX-License-Identifier: MPL-2.0
// Runs the game without picture and sound, as fast as it goes: from a disc image or an unpacked disc, interpreted or
// compiled. It plays recorded input, keeps a log of everything that happens, which is the same for each run, and records
// the graphics commands. Not part of the app.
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
#include <set>
#include <sstream>
#include <string>
#include <thread>

#include "disc/image.h"
#include "fifo_writer.h"
#include "gx/bounding_box.h"
#include "guest_map.h"
#include "gx/parser.h"
#include "gx/pipe.h"
#include "hardware.h"
#include "input/recording.h"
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
    fputs("headless <disc folder or image> <map> [options]\n"
          "  --code <folder>            compiled code, made there if it is missing (default: interpreted)\n"
          "  --interpret                interprets all the same; with the functions that runs with that code found missing\n"
          "  --fields <n>               stops after n television fields (default 2000)\n"
          "  --rate <n>                 60 or 120 of them in a second\n"
          "  --log <file>               everything that happens, with its time\n"
          "  --watch <name>             a number of the game (in the map): its changes go to the log and the output\n"
          "  --memory <file>            the console's memory at the end\n"
          "  --text <name>              the same for a text of the game\n"
          "  --place <name> <n>         three numbers with a point, each n fields: where something is\n"
          "  --input <file>             what the player does (input/recording.h)\n"
          "  --write-input <file>       what the game got of it, step by step\n"
          "  --press <n>                holds 2 in 3 of n readings of the remote\n"
          "  --saves <folder>           keeps the save files there\n"
          "  --record <file> <n> <m>    m pictures from picture n on, for gx_replay\n"
          "  --pictures <folder> <n,n>  the first picture after each of these fields: <folder>/<field>.dff\n",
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
struct Watched { std::string name; uint32_t address, value; bool text; uint32_t each; std::string last; };
std::vector<Watched> g_watched;
uint32_t g_press_every = 0, g_readings = 0;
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

[[noreturn]] void finish(int status) {
    printf("fields %u, pictures %u, boxes that may be too large %u\n", console::machine.video.fields, g_pictures, g_box.unsure());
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
    if (name.starts_with("request ")) name = "request";
    if (name == "interrupt") name += " " + std::to_string(__builtin_ctz(a));
    g_counts[name]++;
}

void retrace(uint32_t fields) {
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
    if (fields >= g_last_field) finish(0);
}

input::Remote player(uint64_t time) {
    input::Remote remote = g_input.at(time);
    if (g_press_every && ++g_readings % g_press_every < 3) remote.buttons |= input::kTwo;
    if (g_input_log) g_input_log->add(time, remote);
    return remote;
}

class Reports : public gx::Output {
    void draw(const gx::Registers& r, const gx::Draw& d) override { g_box.draw(r, d); }
    void action(const gx::Registers& r, uint8_t reg, uint32_t value, uint64_t) override {
        g_box.action(r, reg, value);
        const gx::BoundingBox::Box b = g_box.box();
        const console::DrawnBox box{b.left, b.right, b.top, b.bottom};
        if (reg == gx::bp::kDrawDone && (value & 2)) console::graphics_signal(console::kDrawn, box);
        if (reg == gx::bp::kToken) console::graphics_signal(value & 0xFFFF, box);
        if (reg == gx::bp::kTokenInterrupt) console::graphics_signal((value & 0xFFFF) | console::kWithInterrupt, box);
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
                g_record.writer.reset(), g_record.count = 0;
            }
        }
        if (!g_record.writer && g_single.next) {
            g_record.file = g_single.folder + "/" + std::to_string(g_single.next) + ".dff", g_record.count = 1, g_single.next = 0;
            g_record.writer = std::make_unique<FifoWriter>(g_parser.registers(), graphics_memory());
        } else if (!g_record.writer && g_record.count && g_pictures == g_record.from) {
            g_record.writer = std::make_unique<FifoWriter>(g_parser.registers(), graphics_memory());
        }
    }
}

gx::Pipe g_pipe(commands, ppc_ptr(guestmap::kTextBase));

// for the interpreter: where functions start, which is where threads may change (interpreter.h)
void mark_functions(const recomp::Program& program) {
    for (uint32_t at : program.entries) g_ppc_text_table[(at - guestmap::kTextBase) / 4] = ppc_dispatch;
}

int run(int argc, char** argv) {
    if (argc < 3) usage();
    std::string code, error, folder = argv[1];
    bool interpret = false;
    std::vector<Watched> watched;
    wii::Bytes text;
    console::Start start{};
    for (int i = 3; i < argc; i++) {
        const std::string option = argv[i];
        const auto next = [&] { return ++i < argc ? argv[i] : (usage(), nullptr); };
        if (option == "--code") code = next();
        else if (option == "--interpret") interpret = true;
        else if (option == "--fields") g_last_field = (uint32_t)atoi(next());
        else if (option == "--rate") start.pictures = (uint32_t)atoi(next());
        else if (option == "--log") { if (!(g_log = fopen(next(), "w"))) usage(); }
        else if (option == "--watch") watched.push_back({next(), 0, 0, false, 0, ""});
        else if (option == "--text") watched.push_back({next(), 0, 0, true, 0, ""});
        else if (option == "--place") watched.push_back({next(), 0, 0, false, (uint32_t)std::max(1, atoi(next())), ""});
        else if (option == "--input") { text = read_file(next()); if (!g_input.read({text.begin(), text.end()}, error)) fatal("%s", error.c_str()); }
        else if (option == "--write-input") { FILE* f = fopen(next(), "w"); if (!f) usage(); g_input_log = std::make_unique<input::Recorder>(f); }
        else if (option == "--saves") start.settings.save_folder = next();
        else if (option == "--memory") g_memory_file = next();
        else if (option == "--press") g_press_every = (uint32_t)atoi(next());
        else if (option == "--record") g_record.file = next(), g_record.from = (uint32_t)atoi(next()), g_record.count = (uint32_t)atoi(next());
        else if (option == "--pictures") {
            g_single.folder = next();
            std::istringstream fields(next());
            for (std::string f; std::getline(fields, f, ',');) g_single.fields.insert((uint32_t)atoi(f.c_str()));
            std::filesystem::create_directories(g_single.folder);
        }
        else usage();
    }
    if (start.pictures != 60 && start.pictures != 120) usage();

    std::unique_ptr<disc::Partition> disc;
    if (std::filesystem::exists(folder + "/sys/boot.bin")) disc = disc::open_folder(folder, error);
    else if (const auto image = disc::Image::open(folder, error)) disc = image->partition(error);
    const wii::Bytes map = read_file(argv[2]);
    wii::Bytes dol, packed;
    if (disc && (!disc->file("/main.dol", dol) || !disc->file("rel/relF.bin", packed))) fatal("the disc has no program");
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

    for (Watched& w : watched) {
        if (!names.count(w.name)) fatal("the map has no %s", w.name.c_str());
        w.address = names[w.name];
        g_watched.push_back(w);
    }
    hardware::connect(&g_pipe);
    console::set_module(std::move(module));
    console::g_trace = note, console::g_on_retrace = retrace, console::g_player = player;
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
