#ifdef _WIN32
#include <windows.h>
#endif

#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/ucontext.h>
#elif !defined(_WIN32)
#include <ucontext.h>
#endif

#include <algorithm>
#include <cerrno>
#include <bit>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "crash_info.h"
#include "guest_map.h"
#include "hardware.h"
#include "platform.h"
#include "recomp/build_code.h"
#include "recomp/compile.h"
#include "recomp/interpreter.h"
#include "recomp/loader.h"
#include "recomp/missed.h"
#include "recomp/plan.h"
#include "recomp/program.h"
#include "recomp_table.h"
#include "sha256.h"
#include "runtime.h"

namespace fs = std::filesystem;

extern "C" const char superpaperflip_ops_bc[], superpaperflip_ops_bc_end[];

void log_msg(const char* format, ...) {
    va_list a;
    va_start(a, format);
    vfprintf(stderr, format, a);
    fputc('\n', stderr);
    va_end(a);
}
void fatal(const char* format, ...) {
    char text[256];
    va_list a;
    va_start(a, format);
    vsnprintf(text, sizeof text, format, a);
    va_end(a);
    throw std::runtime_error(text);
}

namespace {

constexpr uint32_t kText = 0x80004000, kData = 0x80500000, kStack = 0x817F0000, kList = 0x80510000;
int g_failed = 0;
unsigned g_ticks = 0, g_entries = 0, g_interrupts = 0;
std::vector<uint32_t> g_clock;  // ppc_clock: the stack pointer and how far the budget was exceeded
uint32_t g_special[1024], g_msr;
std::vector<uint8_t> g_commands;  // what came out of the pipe
bool g_note = false;              // a fault is noted for the next start
std::map<std::string, uint32_t> g_labels;
std::vector<uint32_t> g_chain;  // for ppc_entry: where the functions entered next continue

void check(const char* what, bool ok) {
    printf("%s %s\n", ok ? "ok    " : "FAILED", what);
    fflush(stdout);
    g_failed += !ok;
}

class Code {
public:
    void label(const char* name) { labels_[name] = here(); }
    void put(uint32_t w) { words_.push_back(w); }
    void d(uint32_t op, uint32_t rt, uint32_t ra, int32_t v) { put(op << 26 | rt << 21 | ra << 16 | (v & 0xFFFF)); }
    void x(uint32_t rt, uint32_t ra, uint32_t rb, uint32_t op) { put(31u << 26 | rt << 21 | ra << 16 | rb << 11 | op << 1); }
    void load(uint32_t r, uint32_t v) { d(15, r, 0, (int32_t)(v >> 16)), d(24, r, r, (int32_t)(v & 0xFFFF)); }
    void pointer(uint32_t r, const char* name) { pointers_.push_back({here(), name}), load(r, 0); }
    void branch(const char* name, bool link) { jumps_.push_back({words_.size(), name}), put(18u << 26 | link); }
    void branch_if(uint32_t bo, uint32_t bit, const char* name, bool link = false) { jumps_.push_back({words_.size(), name}), put(16u << 26 | bo << 21 | bit << 16 | link); }
    void enter() { d(37, 1, 1, -32), put(0x7C0802A6), d(36, 0, 1, 36), d(36, 31, 1, 28), d(36, 30, 1, 24); }
    void leave() { d(32, 31, 1, 28), d(32, 30, 1, 24), d(32, 0, 1, 36), put(0x7C0803A6), d(14, 1, 1, 32), put(0x4E800020); }
    bool fill(recomp::Program& p, std::string& err);

private:
    uint32_t here() const { return kText + 4 * (uint32_t)words_.size(); }
    std::vector<uint32_t> words_;
    std::map<std::string, uint32_t> labels_;
    std::vector<std::pair<size_t, std::string>> jumps_;
    std::vector<std::pair<uint32_t, std::string>> pointers_;
};

bool Code::fill(recomp::Program& p, std::string& err) {
    for (auto& [at, name] : jumps_) words_[at] |= (labels_.at(name) - (kText + 4 * (uint32_t)at)) & (words_[at] >> 26 == 18 ? 0x03FFFFFC : 0xFFFC);
    for (auto& [at, name] : pointers_) {
        const uint32_t to = labels_.at(name), i = (at - kText) / 4;
        words_[i] |= to >> 16, words_[i + 1] |= to & 0xFFFF;
        p.entries.push_back(to);
    }
    g_labels = labels_;
    p.entry = kText;
    p.sha256 = "test";
    recomp::Section text{kText, true, {}};
    for (uint32_t w : words_)
        for (int shift : {24, 16, 8, 0}) text.bytes.push_back((uint8_t)(w >> shift));
    p.add(std::move(text));
    return p.discover(err);
}

bool test_program(recomp::Program& p, std::string& err) {
    Code c;
    c.enter();
    c.d(11, 0, 3, 1);
    c.branch_if(12, 2, "throws");
    c.d(11, 0, 3, 2);
    c.branch_if(12, 2, "faults");
    c.d(11, 0, 3, 3);
    c.branch_if(12, 2, "unseen");
    c.d(11, 0, 3, 4);
    c.branch_if(12, 2, "unseen_last");
    c.d(11, 0, 3, 5);
    c.branch_if(12, 2, "unseen_leaf");
    c.branch("work", true);
    c.d(14, 3, 0, 41);
    c.branch("tick", true);
    c.load(9, kData);
    c.d(36, 3, 9, 12);
    c.leave();
    c.label("throws");
    c.branch("thrower", true);
    c.leave();
    c.label("faults");
    c.branch("faulter", true);
    c.leave();

    c.label("unseen");
    c.branch("unseen_register", true);
    c.leave();
    c.label("unseen_last");
    c.branch("ends_in_tail", true);
    c.branch("unseen_in_tail", true);
    c.leave();
    c.label("unseen_leaf");
    c.branch("unseen_in_leaf", true);
    c.leave();

    c.label("work");
    c.enter();
    c.d(14, 3, 0, 20);
    c.branch("fib", true);
    c.load(9, kData);
    c.d(36, 3, 9, 0);
    c.d(48, 1, 9, 16);
    c.d(48, 2, 9, 20);
    c.d(48, 3, 9, 24);
    c.put(59u << 26 | 4 << 21 | 1 << 16 | 2 << 11 | 3 << 6 | 29 << 1);
    c.d(52, 4, 9, 4);
    c.put(56u << 26 | 5 << 21 | 9 << 16 | 1 << 12 | 32);
    c.put(60u << 26 | 5 << 21 | 9 << 16 | 1 << 12 | 40);
    c.pointer(12, "sum");
    c.put(0x7D8903A6);
    c.d(14, 3, 0, 1000);
    c.put(0x4E800421);
    c.load(9, kData);
    c.d(36, 3, 9, 8);
    c.branch("mirrors", true);
    c.branch("system", true);
    c.branch("tie", true);
    c.load(9, kData), c.d(32, 12, 9, 192);
    c.put(0x7D8903A6), c.d(14, 3, 0, 5);
    c.label("calls_hidden");
    c.put(0x4E800421), c.put(0x4E800421);
    c.d(36, 3, 9, 196);
    c.branch("flush", true);
    c.branch("draw", true);
    c.branch("replaced", true);
    c.load(9, kData), c.d(36, 3, 9, 220);
    c.branch("sited", true);
    c.d(36, 3, 9, 260);
    c.leave();

    c.label("replaced");  // by our function "native"
    c.d(14, 3, 0, 1);
    c.put(0x4E800020);

    for (const char* name : {"tick", "throws_out"}) c.label(name), c.put(0x4E800020);  // by ours as well

    c.label("sited");
    c.d(48, 1, 9, 16), c.d(11, 0, 3, 0);
    c.label("site_branch");  // not taken without our function
    c.branch_if(12, 2, "site_float");
    c.d(14, 3, 0, 1);
    c.label("site_float");
    c.d(52, 1, 9, 256);
    c.label("site_off");  // its word is 0
    c.d(14, 0, 0, 1);
    c.label("site_jump");  // left out by our function
    c.d(14, 3, 3, 100);
    c.label("site_end");
    c.put(0x4E800020);

    c.label("fib");
    c.enter();
    c.d(11, 0, 3, 2);
    c.branch_if(12, 0, "fib_out");
    c.x(3, 31, 3, 444);
    c.d(14, 3, 3, -1);
    c.branch("fib", true);
    c.x(3, 30, 3, 444);
    c.d(14, 3, 31, -2);
    c.branch("fib", true);
    c.x(3, 3, 30, 266);
    c.label("fib_out");
    c.leave();

    c.label("sum");
    c.d(14, 4, 0, 0);
    c.put(0x7C6903A6);
    c.label("sum_more");
    c.x(4, 4, 3, 266);
    c.d(14, 3, 3, -1);
    c.branch_if(16, 0, "sum_more");
    c.x(4, 3, 4, 444);
    c.put(0x4E800020);

    // a store at one address of a word, then one at its other address, then a load at the first: for each way
    // to the uncached address
    c.label("mirrors");
    c.load(4, kData + 64);
    c.d(14, 5, 0, 1), c.d(14, 6, 0, 2);
    const auto both = [&](uint32_t to, int32_t result) {
        c.d(36, 5, 4, 0), c.d(36, 6, to, 0), c.d(32, 7, 4, 0);
        c.d(36, 7, 4, result);
        c.d(36, 5, 4, 0);  // the store above must not be seen as the last one
        c.d(32, 7, to, 0), c.d(36, 7, 4, result + 4);
    };
    c.load(7, kData + 64 + guestmap::kUncached), c.x(7, 8, 7, 444), both(8, 8);
    c.d(15, 8, 4, 0x4000), both(8, 16);      // addis
    c.d(25, 4, 8, 0x4000), both(8, 24);      // oris
    c.d(27, 4, 8, 0x4000), both(8, 32);      // xoris
    c.d(15, 7, 0, 0x4000), c.x(8, 4, 7, 266), both(8, 40);  // lis, add
    c.load(8, kData + 64 + guestmap::kUncached), c.d(15, 9, 8, -0x4000);
    c.d(36, 5, 8, 0), c.d(36, 6, 9, 0), c.d(32, 7, 8, 0), c.d(36, 7, 4, 48);  // back to the cached one
    c.d(32, 8, 4, 60);                                                        // an uncached one from memory
    c.put(29u << 26 | 8 << 21 | 0x4000), c.branch_if(12, 2, "no_mirror");  // andis. r0, r8, 0x4000
    c.put(21u << 26 | 8 << 21 | 9 << 16 | 2 << 6 | 0);                            // rlwinm r9, r8, 0, 2, 0
    c.d(36, 5, 8, 0), c.d(36, 6, 9, 0), c.d(32, 7, 8, 0), c.d(36, 7, 4, 56);
    c.label("no_mirror");
    c.put(0x4E800020);

    // interrupts off and on again as OSDisableInterrupts and OSRestoreInterrupts do it, special registers, a reservation
    c.label("system");
    c.load(4, kData + 128);
    c.put(0x7CA000A6), c.d(36, 5, 4, 0);      // mfmsr
    c.put(0x54A6045E), c.put(0x7CC00124);     // rlwinm r6, r5, 0, 17, 15; mtmsr
    c.put(0x7CC000A6), c.d(36, 6, 4, 4);
    c.put(0x7CA00124);
    c.put(0x7CB0FAA6), c.d(24, 5, 5, 8), c.put(0x7CB0FBA6);  // HID0
    c.put(0x7C0004AC), c.put(0x4C00012C), c.put(0x44000002), c.x(0, 0, 4, 982);  // sync, isync, sc, icbi
    c.x(5, 0, 4, 20), c.d(14, 5, 5, 1), c.put(0x7CA0212D), c.put(0x7CC00026), c.d(36, 6, 4, 8);  // lwarx, stwcx., mfcr
    c.put(0x7CA0212D), c.put(0x7CC00026), c.d(36, 6, 4, 12);
    c.put(0x4E800020);

    c.label("tie");
    c.load(9, kData);
    c.d(50, 1, 9, 224), c.d(50, 2, 9, 232), c.d(50, 3, 9, 240);
    c.put(59u << 26 | 4 << 21 | 1 << 16 | 2 << 11 | 3 << 6 | 29 << 1);
    c.d(52, 4, 9, 248);
    c.put(0x4E800020);

    // eight words into memory through the pipe, and read there after a sync
    c.label("flush");
    c.load(4, kData), c.load(7, kList + 128);
    c.d(15, 9, 0, 0xCC00), c.d(15, 8, 0, 0xCC01);
    c.d(14, 5, 0, 0), c.d(44, 5, 9, 2);
    c.load(5, (kList & 0x1FFFFFFF) + 128), c.d(36, 5, 9, 0x3014);
    c.d(14, 6, 0, 77);
    for (int i = 0; i < 8; i++) c.d(36, 6, 8, -0x8000);
    c.put(0x7C0004AC), c.d(32, 6, 7, 28), c.d(36, 6, 4, 252);
    c.put(0x4E800020);

    // the graphics pipe: 100 rounds of every size, then a display list that is longer than its buffer
    c.label("draw");
    c.enter();
    c.load(4, kData);
    c.d(48, 1, 4, 16), c.d(48, 2, 4, 20);
    c.put(4u << 26 | 3 << 21 | 1 << 16 | 2 << 11 | 528 << 1);  // ps_merge00
    c.d(15, 8, 0, 0xCC01), c.d(14, 10, 8, -0x8000), c.d(15, 9, 0, 0xCC00);
    c.d(14, 5, 0, 0x10), c.d(44, 5, 9, 2);
    c.d(14, 6, 0, 100), c.put(0x7CC903A6);
    c.label("round");
    c.d(38, 6, 8, -0x8000), c.d(44, 6, 10, 0), c.d(36, 6, 8, -0x8000), c.d(52, 1, 8, -0x8000);
    c.put(60u << 26 | 3 << 21 | 10 << 16), c.put(60u << 26 | 3 << 21 | 10 << 16 | 1 << 12);
    c.d(14, 6, 6, -1);
    c.branch_if(16, 0, "round");
    c.d(14, 6, 0, 0), c.d(36, 6, 10, 0), c.d(36, 6, 10, 0), c.d(37, 6, 8, -0x8000);
    c.d(44, 6, 9, 2);
    c.load(5, (kList & 0x1FFFFFFF) + 0x40), c.d(36, 5, 9, 0x3010);
    c.d(14, 5, 5, -0x40), c.d(36, 5, 9, 0x300C), c.d(36, 5, 9, 0x3014);
    c.d(14, 6, 0, 40), c.put(0x7CC903A6);
    c.label("word");
    c.d(36, 6, 10, 0), c.d(14, 6, 6, -1);
    c.branch_if(16, 0, "word");
    c.d(38, 6, 10, 0);
    c.d(32, 6, 9, 0x3014), c.d(36, 6, 4, 200);
    c.d(36, 5, 9, 0x3014);  // the single byte is gone
    c.d(14, 5, 0, 0x10), c.d(44, 5, 9, 2);
    for (int i = 0; i < 8; i++) c.d(36, 5, 10, 0);
    c.d(14, 5, 0, 0x300C), c.x(7, 9, 5, 266), c.d(32, 6, 7, 0), c.d(36, 6, 4, 204);  // an address known only in part
    c.d(14, 3, 9, 0x3010);
    c.branch("read_register", true);
    c.load(4, kData), c.d(36, 3, 4, 208);
    c.leave();
    c.label("read_register");
    c.d(32, 3, 3, 0);
    c.put(0x4E800020);
    c.label("unseen_register");
    c.load(4, kData), c.d(32, 5, 4, 212), c.d(32, 6, 5, 0), c.d(36, 6, 4, 216);
    c.put(0x4E800020);

    for (const char* name : {"unseen_in_tail", "unseen_in_leaf"}) {
        c.label(name);
        c.load(4, kData), c.d(32, 5, 4, 212), c.d(32, 6, 5, 0), c.d(36, 6, 4, 216);
        c.put(0x4E800020);
    }
    c.label("ends_in_tail");
    c.d(14, 3, 3, 1);
    c.branch("unseen_in_tail", false);

    c.d(14, 3, 3, 1000);  // nothing leads here, nor to the second instruction, except the address the test puts into memory
    c.label("hidden");
    c.d(14, 3, 3, 10);
    c.put(0x4E800020);

    c.label("outer");
    c.enter();
    c.d(14, 3, 0, 5);
    c.branch("inner", true);
    c.label("after_inner");
    c.d(14, 3, 3, 1);
    c.leave();
    c.label("outer_if");
    c.enter();
    c.d(14, 3, 0, 5), c.d(11, 0, 3, 5);
    c.branch_if(12, 2, "inner", true);
    c.label("after_inner_if");
    c.d(14, 3, 3, 1);
    c.leave();
    c.label("inner");
    c.d(14, 3, 3, 100);
    c.put(0x4E800020);

    c.label("thrower");
    c.enter();
    c.branch("throws_out", true);
    c.leave();

    c.label("faulter");
    c.enter();
    c.load(4, kData);
    c.d(32, 4, 4, 60);
    c.d(36, 3, 4, 0);
    c.branch("fib", true);
    c.leave();
    return c.fill(p, err);
}

void native(Cpu* c) { c->r[3] = 42; }
void tick(Cpu* c) { c->r[3]++, g_ticks++; }
void throws_out(Cpu*) { throw std::runtime_error("thrown"); }

void take_branch(Cpu* c) { c->cr[2] = 1; }
void triple(Cpu* c) { c->f[1].ps0 *= 3; }
void add_one(Cpu* c) { c->r[3]++; }
void jump(Cpu* c) { if (c->pc == g_labels.at("site_jump")) c->pc = 0; }

recomp::Source g_source{"test", "test program 1", test_program, {}, {}};

// finds out where the functions that ours replace and the instructions of "sited" are
void add_native() {
    recomp::Program p;
    std::string error;
    if (!test_program(p, error)) return;
    g_source.natives = {{g_labels.at("replaced"), native}, {g_labels.at("tick"), tick}, {g_labels.at("throws_out"), throws_out}};
    g_source.sites = {{g_labels.at("site_branch"), take_branch}, {g_labels.at("site_float"), triple}, {g_labels.at("site_jump"), jump, g_labels.at("site_end")},
                      {g_labels.at("site_end"), add_one, 0, kText}, {g_labels.at("site_off"), add_one, 0, kList + 0x1000}};
}

uint32_t read32(uint32_t at) {
    return __builtin_bswap32(*(const volatile uint32_t*)(PPC_MEM_BASE + at));  // volatile: memory has two addresses
}
void write32(uint32_t at, uint32_t v) {
    *(volatile uint32_t*)(PPC_MEM_BASE + at) = __builtin_bswap32(v);
}

Cpu& new_cpu() {
    static Cpu c;
    memset(&c, 0, sizeof c);
    return c;
}

void call(uint32_t mode, bool preempt, bool interpret = false) {
    Cpu& c = new_cpu();
    c.r[1] = kStack;
    c.r[3] = mode;
    c.gqr[1] = 0x00040004;
    c.preempt = preempt;
    c.msr = 0x9032;
    recomp::g_interpret_all = interpret;
    if (interpret) return recomp::interpret(&c, g_recomp_entry_point), (void)(g_msr = c.msr);
    for (unsigned i = 0; i < g_recomp_func_count; i++)
        if (g_recomp_funcs[i].addr == g_recomp_entry_point) return g_recomp_funcs[i].fn(&c), (void)(g_msr = c.msr);
    throw std::runtime_error("no entry");
}

gx::Pipe g_pipe([](const uint8_t* data, size_t size) { g_commands.insert(g_commands.end(), data, data + size); }, PPC_MEM_BASE + guestmap::kTextBase);

// what the function "draw" writes
std::vector<uint8_t> commands() {
    std::vector<uint8_t> all;
    const auto add = [&](uint32_t v, int size) {
        while (size--) all.push_back((uint8_t)(v >> 8 * size));
    };
    for (uint32_t i = 100; i; i--) add(i, 1), add(i, 2), add(i, 4), add(0x3FC00000, 4), add(0x3FC00000, 4), add(0xC0100000, 4), add(0x0100, 2);
    add(0, 4), add(0, 4), add(0, 4);
    for (int i = 0; i < 8; i++) add(0x10, 4);
    return all;
}
bool list_recorded() {
    bool same = true;
    for (uint32_t line = 0; line < 3; line++)  // the last two lines replaced the first two
        for (uint32_t i = 0; i < 8; i++) same &= read32(kList + 32 * line + 4 * i) == 40 - 8 * (line < 2 ? line + 3 : line) - i;
    return same && read32(kList + 96) == 0;
}

bool start(const std::string& folder) {
    if (!mem::init()) return false;
    hardware::connect(&g_pipe);
    recomp::set_natives(g_source.natives);
    std::string error;
    if (!recomp::load_game_code(g_source, folder + "/code", error)) {
        printf("%s\n", error.c_str());
        return false;
    }
    mem::index_functions();
    crash_info::index_functions();
    recomp::Program p;
    if (!test_program(p, error)) return false;
    for (const recomp::Section& s : p.sections) memcpy(PPC_MEM_BASE + s.addr, s.bytes.data(), s.bytes.size());
    return true;
}

// What the code takes off the budget, and where it stops for the clock, is the same whether it is compiled or interpreted.
void clock_tests() {
    std::vector<uint32_t> seen[2];
    unsigned entries[2], interrupts[2];
    int32_t left[2];
    for (const bool interpret : {false, true}) {
        Cpu& c = new_cpu();
        c.r[1] = kStack, c.gqr[1] = 0x00040004, c.msr = 0x9032, c.preempt = 1, c.budget = 100;
        g_clock.clear(), g_entries = g_interrupts = 0;
        g_ppc_waiting = 1;
        recomp::g_interpret_all = interpret;
        if (interpret) recomp::interpret(&c, g_labels.at("work"));
        else g_ppc_text_table[(g_labels.at("work") - guestmap::kTextBase) / 4](&c);
        g_ppc_waiting = 0;
        seen[interpret] = g_clock, entries[interpret] = g_entries, interrupts[interpret] = g_interrupts, left[interpret] = c.budget;
    }
    recomp::g_interpret_all = false;
    check(("the clock stops the code at the same places, " + std::to_string(seen[0].size()) + " times").c_str(), seen[0].size() > 10 && seen[0] == seen[1] && left[0] == left[1]);
    check("functions are entered equally often", entries[0] == entries[1] && entries[0] > 1000);
    check("an interrupt that waits comes when they are allowed again", interrupts[0] == 1 && interrupts[1] == 1);
}

struct Counted {
    int& n;
    ~Counted() { n++; }
};

void fault(int, void* address, uintptr_t pc) {
    uint32_t ea, function, offset;
    if (mem::guest_address(address, ea)) {
        fprintf(stderr, "fault at %08X\n", ea);
        if (g_note && hardware::is_register(ea) && crash_info::guest_function(pc, &function, &offset)) recomp::note_hardware(function, ea);
    }
    platform::print_backtrace(-1);
}

#ifndef _WIN32
uintptr_t program_counter(void* context) {
    const auto& c = ((ucontext_t*)context)->uc_mcontext;
#if defined(__aarch64__) && defined(__APPLE__)
    return (uintptr_t)c->__ss.__pc;
#elif defined(__APPLE__)
    return (uintptr_t)c->__ss.__rip;
#elif defined(__aarch64__)
    return (uintptr_t)c.pc;
#else
    return (uintptr_t)c.gregs[REG_RIP];
#endif
}
FILE* _popen(const char* command, const char* mode) { return popen(command, mode); }
void _pclose(FILE* p) { pclose(p); }
#endif

// what this program prints when the game code writes to `at`
std::string output_of_fault(const std::string& self, const std::string& folder, uint32_t at) {
    std::string out, command = "\"" + self + "\" --fault \"" + folder + "\" " + std::to_string(at) + " 2>&1";
#ifdef _WIN32
    command = "\"" + command + "\"";
#endif
    if (FILE* p = _popen(command.c_str(), "r")) {
        char buf[512];
        while (fgets(buf, sizeof buf, p)) out += buf;
        _pclose(p);
    }
    return out;
}

std::string read_text(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

#ifdef _WIN32
void write_text(const std::string& file, const char* text) { std::ofstream(file, std::ios::binary) << text; }

template <class Work>
bool while_held(const std::string& file, DWORD share, Work work) {
    const HANDLE h = CreateFileA(file.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::thread end([h] {
        Sleep(400);
        CloseHandle(h);
    });
    const bool ok = work();
    end.join();
    return ok && h != INVALID_HANDLE_VALUE;
}

void file_tests(const std::string& folder) {
    const std::string saved = folder + "/data00.bin", part = saved + ".part1", in = folder + "/held", out = folder + "/moved";
    const auto put = [&] { return rename(part.c_str(), saved.c_str()) == 0; };
    write_text(saved, "old"), write_text(part, "new");
    check("a save replaces one another program holds for a moment", while_held(saved, FILE_SHARE_READ | FILE_SHARE_WRITE, put) && read_text(saved) == "new");
    write_text(part, "newer");
    check("a save another program holds for a moment gets its name", while_held(part, FILE_SHARE_READ | FILE_SHARE_WRITE, put) && read_text(saved) == "newer");
    check("a save another program holds alone for a moment is read", while_held(saved, 0, [&] { return read_text(saved) == "newer"; }));
    std::error_code e;
    write_text(part, "newest");
    check("settings replace a file another program holds for a moment", while_held(saved, FILE_SHARE_READ | FILE_SHARE_WRITE, [&] {
        fs::rename(part, saved, e);
        return !e;
    }) && read_text(saved) == "newest");
    fs::create_directories(in);
    write_text(in + "/file", "x");
    check("a folder with a file another program holds for a moment gets its name", while_held(in + "/file", FILE_SHARE_READ | FILE_SHARE_WRITE, [&] {
        fs::rename(in, out, e);
        return !e;
    }) && read_text(out + "/file") == "x");
    const ULONGLONG start = GetTickCount64();
    fs::rename(in, out, e);
    check("a missing file is reported at once", e && rename(part.c_str(), saved.c_str()) != 0 && errno == ENOENT && GetTickCount64() - start < 1000);
    const int fd = open(saved.c_str(), O_RDONLY);
    check("a file open for reading is flushed", fsync(fd) == 0);
    close(fd);
}

#endif

// Four processes, and for `seconds` the system waits for memory in this share of the time. Returns how many are ended.
int ended_by(double seconds, double share) {
    recomp::Stall stall;
    double average = 0, all = 0;
    int ended = 0;
    for (double now = 0; now < 40; now += 0.05) {
        const double waits = now >= 5 && now < 5 + seconds ? share : 0;
        all += waits * 0.05, average += (waits * 100 - average) * 0.05 / 10;  // as the kernel's goes down
        if (ended < 3 && stall.too_much(now, average, all)) ended++, stall.ended(now, all);
    }
    return ended;
}
void stall_tests() {
    check("a moment in which memory is short ends one process", ended_by(1.2, 1) == 1);
    check("one that lasts ends more", ended_by(20, 0.5) == 3);
    check("a little of it ends none", ended_by(30, 0.05) == 0);
}

void memory_tests() {
    using namespace guestmap;
    bool same = true;
    uint32_t n = 0;
    const uint32_t places[] = {kTextBase, kModuleBase - 4, kModuleBase, kModBase, kModBase + kModSize - 4, kMem2Base, kMem2Base + kMem2Size - 4};
    for (uint32_t at : places) write32(at, ++n), same &= read32(at + kUncached) == n;
    n = 0;
    for (uint32_t at : places) same &= read32(at) == ++n;
    for (uint32_t at : places) write32(at + kUncached, ++n), same &= read32(at) == n;
    check("memory is the same at its cached and uncached addresses", same);
    write32(kLockedCache + kLockedCacheSize - 4, 5);
    check("locked cache", read32(kLockedCache) == 0 && read32(kLockedCache + kLockedCacheSize - 4) == 5);
    bool found = true;
    for (unsigned i = 0; i < g_recomp_func_count; i++) found &= g_ppc_text_table[(g_recomp_funcs[i].addr - kTextBase) / 4] == g_recomp_funcs[i].fn;
    check("functions are found by address", found && !g_ppc_text_table[0] && !g_ppc_text_table[kTextSize / 4 - 1]);
}

std::string noted_line() {
    char text[96];
    snprintf(text, sizeof text, "program test program 1\nfunction %08X from %08X\n", g_labels.at("hidden"), g_labels.at("calls_hidden"));
    return text;
}

// another start of the program, with what the ones before noted
bool next_start(const std::string& folder) {
    std::vector<std::string> objects;
    const std::string code = folder + "/code", key = recomp::code_cache_key(g_source, code);
    std::string error = recomp::compile_code(g_source, code, objects);
    return error.empty() && recomp::finish_code_cache(code, key, objects, error) && start(folder);
}
// 0 if the code is loaded, and what of it is missing is made first, as the app does it
int loads(const std::string& folder) {
    const std::string code = folder + "/code";
    const bool good = recomp::code_cache_ready(code, recomp::code_cache_key(g_source, code)) ? start(folder) : next_start(folder);
    recomp::check_code_at_next_start();  // as if it crashed now
    return !good;
}
// 0 if the function noted by the first start is compiled now
int second_start(const std::string& folder) {
    if (!next_start(folder)) return 1;
    const uint32_t hidden = g_labels.at("hidden");
    write32(kData + 192, hidden);
    call(0, false);
    return !g_ppc_text_table[(hidden - guestmap::kTextBase) / 4] || read32(kData + 196) != 25 || read_text(folder + "/code/missed.txt") != noted_line();
}
bool run_again(const std::string& self, const std::string& folder, const std::string& mode = "--again") {
    std::string command = "\"" + self + "\" " + mode + " \"" + folder + "\"";
#ifdef _WIN32
    command = "\"" + command + "\"";
#endif
    return system(command.c_str()) == 0;
}

// what a compile process on Windows gets from the one that started it; `objects`: what the code was made into
void plan_tests(const std::string& folder, const std::vector<std::string>& objects) {
    recomp::CompileOptions opt;
    opt.source = g_source, opt.hooksText = recomp::hooks_text(g_source), opt.outDir = folder, opt.partKey = recomp::code_part_key();
    opt.opsBitcode.assign(superpaperflip_ops_bc, superpaperflip_ops_bc_end);
    recomp::Plan plan, copy;
    plan.noted.hardware = {kText};
    std::string error;
    if (!plan.make(opt, error)) return check(("the plan is made " + error).c_str(), false);
    const std::string all = plan.write(), sum = recomp::sha1_hex(all);
    check("a plan is read as it was written", copy.read(all, sum) && copy.write() == all && copy.modules == plan.modules && copy.names == plan.names && copy.prog.entries == plan.prog.entries &&
                                                  copy.prog.checked.count(kText) && copy.prog.noted.hardware == plan.noted.hardware);
    recomp::Plan own, got;
    bool same = own.make(opt, error) && got.read(own.write(), recomp::sha1_hex(own.write())) && got.modules.size() == objects.size();
    for (size_t i = 0; same && i < objects.size(); i++) {
        recomp::ModuleSlot s;
        same = got.compile(opt, i, s) && s.kept && s.object == objects[i];
    }
    check("a plan that was read makes the same code", same);
    bool refused = true;
    for (size_t n = 0; n < all.size(); n++) {
        const std::string part = all.substr(0, n);
        recomp::Plan a, b;
        refused &= !a.read(part, sum) && !b.read(part, recomp::sha1_hex(part));
    }
    check("a plan that is cut off is refused", refused);
    std::string changed = all, other = all;
    changed[all.size() / 2] ^= 1, other[4] ^= 1;  // the second: in the mark of the build, which is the first text
    recomp::Plan a, b;
    check("a plan with a changed byte is refused", !a.read(changed, sum));
    check("a plan of another build is refused", !b.read(other, recomp::sha1_hex(other)));
}

int tests(const char* self, const std::string& folder) {
    uint8_t sum[32];
    shasum::Sha256 sha;
    sha.update("abc", 3);
    sha.final(sum);
    check("SHA-256", sum[0] == 0xBA && sum[1] == 0x78 && sum[30] == 0x15 && sum[31] == 0xAD);
    fs::create_directories(folder + "/code");
#ifdef _WIN32
    file_tests(folder);
#endif
    const std::string key = recomp::code_cache_key(g_source, folder + "/code");
    std::vector<std::string> objects;
    std::string error = recomp::compile_code(g_source, folder + "/code", objects);
    if (error.empty()) recomp::finish_code_cache(folder + "/code", key, objects, error);
    check(("the code is made " + error).c_str(), error.empty());
    if (!error.empty()) return 1;
    check("what the analysis found is kept with it", std::any_of(fs::directory_iterator(folder + "/code"), {}, [](const auto& f) { return f.path().extension() == ".functions"; }));
    fs::remove(folder + "/code/parts");
    const auto made = fs::last_write_time(folder + "/code/" + objects.at(0));
    std::vector<std::string> again;
    error = recomp::compile_code(g_source, folder + "/code", again);
    check(("code that stays the same is kept " + error).c_str(), error.empty() && again == objects && fs::last_write_time(folder + "/code/" + objects[0]) == made);
    plan_tests(folder + "/code", objects);
    // files that a failing card changed
    const auto with = [&](const std::string& end) {
        for (const auto& f : fs::directory_iterator(folder + "/code")) if (f.path().string().ends_with(end)) return f.path().string();
        return std::string();
    };
    const auto change = [](const std::string& path, size_t at) {
        std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
        f.seekg((std::streamoff)at);
        const char c = (char)f.get();
        f.seekp((std::streamoff)at), f.put((char)(c ^ 1));
    };
    const std::string listed = with(".functions"), whole = read_text(listed);
    change(listed, whole.size() / 4);
    check("a damaged list of the functions is made anew", run_again(self, folder, "--load") && read_text(listed) == whole);
    const std::string object = folder + "/code/" + objects[0], code = read_text(object);
    change(object, code.size() / 2);
    check("damaged code is found after a crash", fs::exists(folder + "/code/check") && !recomp::code_cache_ready(folder + "/code", key) && !fs::exists(object) && !fs::exists(folder + "/code/check"));
    check("and made anew", run_again(self, folder, "--load") && read_text(object) == code);
    const bool ready = start(folder);
    check("the code is linked in memory", ready);
    if (!ready) return 1;
    for (const int way : {0, 1, 2, 3}) {
        const bool preempt = way & 1, interpret = way & 2;
        printf("%s%s\n", interpret ? "interpreted" : "compiled", preempt ? ", with the entry check" : "");
        memset(PPC_MEM_BASE + kData, 0, 256);
        g_special[1008] = 0x100;
        write32(kData + 16, 0x3FC00000), write32(kData + 20, 0xC0100000), write32(kData + 24, 0x40400000), write32(kData + 32, 0x05070000);
        write32(kData + 192, g_labels.at("hidden"));
        const double numbers[] = {0x1p15 + 0x1p-37, -(0x1p30 + 0x1p6), 0x1p15 + 0x1p-9};
        for (uint32_t i = 0; i < 6; i++) write32(kData + 224 + 4 * i, (uint32_t)(std::bit_cast<uint64_t>(numbers[i / 2]) >> (i & 1 ? 0 : 32)));
        write32(kData + 124, kData + 64 + guestmap::kUncached);
        memset(PPC_MEM_BASE + kList, 0, 256);
        g_commands.clear();
        call(0, preempt, interpret);
        check("calls and recursion", read32(kData) == 6765);
        check("single precision", read32(kData + 4) == 0x40100000);
        check("a sum halfway between two numbers, far smaller than its parts", read32(kData + 248) == std::bit_cast<uint32_t>(0x1p-22f));
        check("indirect call and loop", read32(kData + 8) == 500500);
        check("call of a function of ours", read32(kData + 12) == 42 && g_ticks);
        check("packed numbers", read32(kData + 40) >> 16 == 0x0507);
        bool kept = read32(kData + 64 + 48) == 2;
        for (uint32_t at = 8; at < 48; at += 8) kept &= read32(kData + 64 + at) == 2 && read32(kData + 64 + at + 4) == 1;
        kept &= read32(kData + 64 + 56) == 2;
        check("accesses at both addresses of a word stay in order", kept);
        check("what went through the pipe is in memory after a sync", read32(kData + 252) == 77);
        check("interrupts off and on", read32(kData + 132) == 0x1032 && g_msr == 0x9032);
        check("a function nothing leads to", read32(kData + 196) == 25);
        check("commands through the pipe", g_commands == commands());
        check("a display list recorded into memory", list_recorded() && read32(kData + 200) == ((kList & 0x1FFFFFFF) | 0x20000040));
        check("registers at computed and passed addresses", read32(kData + 204) == (kList & 0x1FFFFFFF) && read32(kData + 208) == (kList & 0x1FFFFFFF) + 0x40);
        check("a native function in place of one of the program", read32(kData + 220) == 42);
        check("our functions before instructions of the program", read32(kData + 260) == 43 && std::bit_cast<float>(read32(kData + 256)) == 3 * std::bit_cast<float>(read32(kData + 16)));
        check("special registers", g_special[1008] == 0x108);
        check("reservation", read32(kData + 128) == 0x9033 && read32(kData + 136) >> 28 == 2 && read32(kData + 140) >> 28 == 0);
    }
    recomp::g_interpret_all = false;
    check("the way through the entry check", g_entries > 1000);
    for (const int way : {0, 1, 2, 3}) {
        const bool interpret = way & 1, conditional = way & 2;
        Cpu& c = new_cpu();
        c.r[1] = kStack - 32, c.r[3] = 7;
        c.preempt = 1;
        g_chain = {g_labels.at(conditional ? "after_inner_if" : "after_inner")};
        const uint32_t at = g_labels.at(conditional ? "outer_if" : "outer");
        if (interpret) recomp::interpret(&c, at);
        else g_ppc_text_table[(at - guestmap::kTextBase) / 4](&c);
        check((std::string(interpret ? "an interpreted" : "a") + " function continues at a " + (conditional ? "conditional call" : "call")).c_str(), c.r[3] == 108 && c.r[1] == kStack);
    }
    check("a function without compiled code is noted once", read_text(folder + "/code/missed.txt") == noted_line());
    check("it is compiled at the next start", recomp::code_cache_key(g_source, folder + "/code") != key && run_again(self, folder));
    for (const auto& [mode, where] : {std::pair{"--unseen3", ""}, {"--unseen4", " at the end of another function"}, {"--unseen5", " after the entry check"}}) {
        fs::remove(folder + "/code/missed.txt");
        int starts = 1;
        while (starts < 7 && !run_again(self, folder, mode)) starts++;
        check(("a register access nobody saw" + std::string(where) + " works after " + std::to_string(starts - 1) + " crashes").c_str(), starts < 7 && (starts > 1) == (mode != std::string("--unseen5")));
    }
    clock_tests();
    stall_tests();
    memory_tests();
    int passed = 0;
    std::string caught;
    try {
        Counted counted{passed};
        call(1, false);
    } catch (const std::runtime_error& e) {
        caught = e.what();
    }
    check("exception through the code", caught == "thrown" && passed == 1);
    // beside the memory, the hardware registers and both ends of the address space
    for (const uint32_t at : {0u, 0x7FFFFFFCu, 0x82000000u, 0x94000000u, 0xC2000000u, 0xCC000000u, 0xCD000000u, 0xCD800000u, 0xE0004000u, 0xFFFFFFFCu}) {
        char text[64];
        snprintf(text, sizeof text, "fault at %08X\n", at);
        const std::string report = output_of_fault(self, folder, at);
        check(("access to " + std::string(text + 9, 8) + " is reported").c_str(), report.find(text) != std::string::npos);
        if (at != 0xCC000000) continue;
#ifdef _WIN32
        printf("%s", report.c_str());
        char frame[64];
        snprintf(frame, sizeof frame, "game function %08X", kText);
        const size_t entry = report.find(frame);
        check("backtrace through the code", entry != std::string::npos && report.find("recomp_test.exe+", entry) != std::string::npos);
#endif
    }
    return g_failed ? 1 : 0;
}

}

extern "C" {
void ppc_unimplemented(Cpu*, uint32_t, uint32_t) { throw std::runtime_error("ppc_unimplemented"); }
void ppc_trap(Cpu*, uint32_t) { throw std::runtime_error("ppc_trap"); }
uint64_t ppc_timebase(Cpu*) { return 0; }
volatile uint32_t g_ppc_waiting = 0;
PPC_PRESERVE(preserve_most) void ppc_clock(Cpu* c) {
    if (g_clock.size() < 10000) g_clock.push_back(c->r[1]), g_clock.push_back((uint32_t)c->budget);
    c->budget += 100;
}
PPC_PRESERVE(preserve_most) void ppc_interrupt(Cpu*) { g_interrupts++; }
uint32_t ppc_mfspr(Cpu*, uint32_t spr, uint32_t) { return g_special[spr]; }
void ppc_mtspr(Cpu*, uint32_t spr, uint32_t v, uint32_t) { g_special[spr] = v; }
void ppc_resume_failed(Cpu*) { abort(); }
PPC_PRESERVE(preserve_most) uint32_t ppc_entry(Cpu*, uint32_t, uint32_t) {
    char text[32];
    snprintf(text, sizeof text, "%u", ++g_entries);
    if (g_chain.empty()) return 0;
    const uint32_t at = g_chain.back();
    g_chain.pop_back();
    return at;
}
}

namespace console {
uint32_t register_read(Cpu*, uint32_t, uint32_t) { throw std::runtime_error("register_read"); }
void register_write(Cpu*, uint32_t address, uint32_t, uint32_t) {
    if (address != 0xCC000002) throw std::runtime_error("register_write");  // that one is the pipe's as well
}
}

int main(int argc, char** argv) {
    add_native();
#ifdef _WIN32
    if (argc == 6 && !strcmp(argv[1], "--prepare-part")) return recomp::compile_part(argv[2], argv[3], argv[4], (size_t)atoll(argv[5])) ? 0 : 1;
#endif
    const bool unseen = argc == 3 && !strncmp(argv[1], "--unseen", 8);
    if (unseen || (argc == 4 && !strcmp(argv[1], "--fault"))) {
#ifdef _WIN32
        platform::on_fault(fault);
#else
        struct sigaction action {};
        action.sa_flags = SA_SIGINFO;
        action.sa_sigaction = [](int, siginfo_t* info, void* context) {
            fault(0, info->si_addr, program_counter(context));
            _exit(1);
        };
        for (int s : {SIGSEGV, SIGBUS}) sigaction(s, &action, nullptr);
#endif
        g_note = unseen;
        if (unseen) {
            if (!next_start(argv[2])) return 1;
            g_pipe.set_end(0x123440);
            write32(kData + 212, 0xCC003010);
            const uint32_t mode = (uint32_t)atoi(argv[1] + 8);
            call(mode, mode == 5);
            return read32(kData + 216) != 0x123440;
        }
        if (start(argv[2])) write32(kData + 60, (uint32_t)strtoul(argv[3], nullptr, 10)), call(2, false);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "--again")) return second_start(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "--load")) return loads(argv[2]);
    if (argc != 2) {
        fprintf(stderr, "usage: recomp_test NEW_FOLDER\n");
        return 2;
    }
    return tests(argv[0], argv[1]);
}
