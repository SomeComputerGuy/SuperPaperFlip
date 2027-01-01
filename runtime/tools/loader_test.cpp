// Tests of the disc reader and the program loader with a small program and disc made here.
#include <cstddef>
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

#include "android/unpack.h"
#include "disc/crypto.h"
#include "disc/game_source.h"
#include "disc/image.h"
#include "guest_map.h"
#include "recomp/missed.h"
#include "recomp/program.h"
#include "recomp/wii_program.h"
#include "recomp_table.h"

namespace fs = std::filesystem;
using wii::Bytes;

#ifdef _WIN32  // for the crash reports of platform_windows.cpp
const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;
#endif

void log_msg(const char* format, ...) {
    va_list a;
    va_start(a, format);
    vfprintf(stderr, format, a);
    fputc('\n', stderr);
    va_end(a);
}

namespace {

int g_failed = 0;

void check(const std::string& what, bool ok) {
    printf("%s %s\n", ok ? "ok    " : "FAILED", what.c_str());
    fflush(stdout);
    g_failed += !ok;
}

void put16(Bytes& b, size_t at, uint32_t v) {
    if (b.size() < at + 2) b.resize(at + 2);
    b[at] = (uint8_t)(v >> 8), b[at + 1] = (uint8_t)v;
}
void put32(Bytes& b, size_t at, uint32_t v) { put16(b, at, v >> 16), put16(b, at + 2, v); }
void put(Bytes& b, size_t at, const Bytes& x) {
    if (b.size() < at + x.size()) b.resize(at + x.size());
    std::copy(x.begin(), x.end(), b.begin() + (ptrdiff_t)at);
}
uint32_t get32(const Bytes& b, size_t at) { return (uint32_t)b[at] << 24 | (uint32_t)b[at + 1] << 16 | (uint32_t)b[at + 2] << 8 | b[at + 3]; }
Bytes code(const std::vector<uint32_t>& words) {
    Bytes b;
    for (uint32_t w : words) put32(b, b.size(), w);
    return b;
}

constexpr uint32_t kText = 0x80004000, kData = 0x80500000, kNop = 0x60000000, kBlr = 0x4E800020;

struct Part {
    uint32_t slot, addr;
    Bytes bytes;
};
Bytes make_dol(const std::vector<Part>& parts) {
    Bytes b(0x100);
    for (const Part& p : parts) {
        const size_t at = b.size();
        put32(b, 4 * p.slot, (uint32_t)at), put32(b, 0x48 + 4 * p.slot, p.addr), put32(b, 0x90 + 4 * p.slot, (uint32_t)p.bytes.size());
        put(b, at, p.bytes);
        b.resize((b.size() + 31) & ~(size_t)31);
    }
    put32(b, 0xE0, kText);
    return b;
}
const Bytes kMain = make_dol({{0, kText, code({kNop, kBlr})}, {7, kData, code({1, 2})}});

// a module with a code, a data and a BSS section and one relocation of each kind
struct Relocation {
    uint32_t skip, type, section, add;
};
Bytes make_module(std::vector<Relocation> own, uint32_t bssSize = 0x40) {
    Bytes b(0x4C);
    constexpr uint32_t kTable = 0x4C, kCode = 0x80, kNumbers = 0xA0, kImports = 0xC0, kList = 0xD0;
    put32(b, 0, 1), put32(b, 0x0C, 4), put32(b, 0x10, kTable), put32(b, 0x20, bssSize), put32(b, 0x28, kImports), put32(b, 0x2C, 16);
    const uint32_t table[] = {0, 0, kCode | 1, 0x20, kNumbers, 0x10, 0, bssSize};
    for (uint32_t i = 0; i < 8; i++) put32(b, kTable + 4 * i, table[i]);
    put(b, kCode, code({0x3C600000, 0x38630000, 0x48000001, kBlr, 0, 0, 0, 0}));
    size_t at = kList;
    const auto list = [&](const std::vector<Relocation>& all) {
        for (const Relocation& r : all) put16(b, at, r.skip), put16(b, at + 2, r.type << 8 | r.section), put32(b, at + 4, r.add), at += 8;
        put16(b, at, 0), put16(b, at + 2, 203 << 8), put32(b, at + 4, 0), at += 8;
    };
    put32(b, kImports, 0), put32(b, kImports + 4, (uint32_t)at);
    list({{0, 202, 1, 0}, {8, 10, 0, kText + 4}});
    put32(b, kImports + 8, 1), put32(b, kImports + 12, (uint32_t)at);
    list(own);
    return b;
}
const std::vector<Relocation> kOwn = {{0, 202, 1, 0}, {2, 6, 3, 0x8010}, {4, 4, 3, 0x8010}, {0, 202, 2, 0}, {4, 1, 1, 0xC}};

// LZ10: the last byte again and again where it repeats
Bytes pack(const Bytes& in) {
    Bytes out = {0x10, (uint8_t)in.size(), (uint8_t)(in.size() >> 8), (uint8_t)(in.size() >> 16)};
    for (size_t at = 0; at < in.size();) {
        const size_t flags = out.size();
        out.push_back(0);
        for (int bit = 7; bit >= 0 && at < in.size(); bit--) {
            size_t n = 0;
            while (at && n < 18 && at + n < in.size() && in[at + n] == in[at - 1]) n++;
            if (n >= 3) out[flags] |= (uint8_t)(1 << bit), out.push_back((uint8_t)((n - 3) << 4)), out.push_back(0), at += n;
            else out.push_back(in[at++]);
        }
    }
    return out;
}

void module_tests() {
    const Bytes file = make_module(kOwn);
    Bytes packed = pack(file), again;
    std::string err;
    check("packed data is unpacked", packed.size() < file.size() && wii::unpack_lz(packed, again, err) && again == file);
    bool refused = true;
    for (size_t n = 0; n < packed.size(); n++) refused &= !wii::unpack_lz(Bytes(packed.begin(), packed.begin() + (ptrdiff_t)n), again, err) && !err.empty();
    check("packed data that ends too early is refused", refused);

    constexpr uint32_t kBase = guestmap::kModuleBase, kEnd = kBase + guestmap::kModuleSize;
    wii::Module m;
    const bool linked = wii::link_module(file, kBase, kEnd, m, err);
    check("a module is linked " + err, linked && m.relocations == 4);
    if (!linked) return;
    check("its BSS lies right behind it", m.bss >= kBase + file.size() && m.bss < kBase + file.size() + 32 && !(m.bss & 31) && m.sections[3].addr == m.bss);
    const uint32_t to = m.bss + 0x8010, value = (get32(m.image, 0x80) << 16) + (uint32_t)(int16_t)get32(m.image, 0x84);
    check("halves of an address", value == to);
    check("a call of the main program", (int32_t)((get32(m.image, 0x88) & 0x3FFFFFC) << 6) >> 6 == (int32_t)(kText + 4 - (kBase + 0x88)));
    check("a pointer to its own code", get32(m.image, 0xA4) == kBase + 0x8C && m.codePointers.size() == 2);
    check("header and tables stay", std::equal(file.begin(), file.begin() + 0x80, m.image.begin()) && std::equal(file.begin() + 0xB0, file.end(), m.image.begin() + 0xB0));

    const std::pair<const char*, std::vector<Relocation>> bad[] = {
        {"a relocation of unknown type", {{0, 202, 1, 0}, {0, 77, 1, 0}}},
        {"a relocation outside its section", {{0, 202, 1, 0}, {0x20, 1, 1, 0}}},
        {"a relocation without a section", {{0, 1, 1, 0}}},
        {"a relocation to a missing section", {{0, 202, 1, 0}, {0, 1, 9, 0}}},
        {"a call out of reach", {{0, 202, 1, 0}, {8, 10, 1, 0x4000000}}},
        {"a call to half an instruction", {{0, 202, 1, 0}, {8, 10, 1, 2}}},
    };
    for (auto& [what, list] : bad) check(std::string(what) + " is refused", !wii::link_module(make_module(list), kBase, kEnd, m, err) && !err.empty());
    check("a module that is too large is refused", !wii::link_module(make_module(kOwn, guestmap::kModuleSize), kBase, kEnd, m, err));
    Bytes twice = file;
    put32(twice, get32(file, 0x28) + 8, 0);
    check("a module with two lists of relocations for the main program is refused", !wii::link_module(twice, kBase, kEnd, m, err) && !err.empty());
    refused = true;
    for (size_t n = 0; n < file.size(); n++) refused &= !wii::link_module(Bytes(file.begin(), file.begin() + (ptrdiff_t)n), kBase, kEnd, m, err);
    check("a module that ends too early is refused", refused);

    recomp::Program p;
    check("main program and module become one program", wii::load_program(kMain, packed, p, err) && p.areas.size() == 2 && p.sections.size() == 4);
    check("code is found by address", p.entry == kText && p.word(kText + 4) == kBlr && p.word(kBase + 0x8C) == kBlr && p.inText(kBase + 0x9C) && !p.inText(kBase + 0xA0) && !p.inText(kData));
    recomp::CodePatch patch;
    patch.writes = {{kText + 5, {0x11, 0x22}}, {kBase + 0x8C, {0x60, 0, 0, 0}}};
    p.change(patch);
    check("a change is in the code and in the bytes", p.word(kText + 4) == ((kBlr & 0xFF0000FF) | 0x112200) && p.word(kBase + 0x8C) == 0x60000000 && p.sections[0].bytes[kText + 5 - p.sections[0].addr] == 0x11);
    Bytes overlapping = file, odd = kMain;
    put32(overlapping, get32(file, 0x10) + 16, 0x9C);
    recomp::Program first, second;
    check("a module with overlapping sections is refused", !wii::load_program(kMain, pack(overlapping), first, err) && !err.empty());
    put32(odd, 0xE0, kText + 2);
    check("a main program that starts at half an instruction is refused", !wii::load_program(odd, packed, second, err) && !err.empty());
    recomp::Program broken;
    check("a main program that ends too early is refused", !wii::load_program(Bytes(kMain.begin(), kMain.begin() + 0x104), packed, broken, err));
}

// a program with a switch whose table is loaded far above the jump, a function only a pointer leads to, one
// nothing leads to, and one only in the program's own index
Bytes make_switch(uint32_t entries, uint32_t bound) {
    constexpr uint32_t kSwitch = 2, kCases = 21, kPointed = 26, kIndexed = 30;
    const auto at = [](uint32_t word) { return kText + 4 * word; };
    const auto addi = [](uint32_t d, uint32_t a, uint32_t v) { return 14u << 26 | d << 21 | a << 16 | (v & 0xFFFF); };
    std::vector<uint32_t> w(33, kNop);
    w[0] = 18u << 26 | 4 * kSwitch | 1, w[1] = kBlr;
    w[2] = 15u << 26 | 5 << 21 | kData >> 16, w[3] = addi(5, 5, kData);
    w[15] = 10u << 26 | 3 << 16 | (bound - 1);              // cmplwi r3, bound - 1
    w[16] = 16u << 26 | 12 << 21 | 1 << 16 | 4 * (25 - 16);  // bgt
    w[17] = 21u << 26 | 3 << 21 | 2 << 11 | 29 << 1;         // slwi r0, r3, 2
    w[18] = 31u << 26 | 12 << 21 | 5 << 16 | 23 << 1;        // lwzx r12, r5, r0
    w[19] = 0x7D8903A6, w[20] = 0x4E800420;                  // mtctr r12, bctr
    w[22] = w[23] = w[24] = w[25] = w[26] = w[29] = w[32] = kBlr;
    w[27] = 0;
    std::vector<uint32_t> numbers;
    for (uint32_t i = 0; i < entries; i++) numbers.push_back(at(kCases + i + (i > 0)));
    numbers.insert(numbers.end(), {0, at(kPointed), at(kIndexed + 1)});
    return make_dol({{0, kText, code(w)}, {7, kData, code(numbers)}, {8, kData + 0x100, code({at(kIndexed), 12, 0})}});
}

void finder_tests() {
    const auto at = [](uint32_t word) { return kText + 4 * word; };
    std::string err;
    recomp::Program p;
    const bool ok = wii::load_program(make_switch(3, 3), {}, p, err) && p.discover(err);
    check("the functions of a program are found " + err, ok && p.entries == std::vector<uint32_t>{at(0), at(2), at(26), at(28), at(30)});
    const auto table = p.jumpTables.find(at(20));
    check("a jump table loaded far above the jump is found", p.jumpTables.size() == 1 && table != p.jumpTables.end() && table->second.table == kData &&
                                                                 table->second.targets == std::vector<uint32_t>{at(21), at(23), at(24)});
    check("what nothing reaches is no code", p.dataWords == std::set<uint32_t>{at(27)} && !p.found.indirectJumps && !p.found.callsToNothing);
    recomp::Program shorter;
    check("a jump table with fewer entries than its bounds check allows is refused", wii::load_program(make_switch(3, 4), {}, shorter, err) && !shorter.discover(err) && !err.empty());
    recomp::Program wrong;
    check("a jump table without entries is refused", wii::load_program(make_switch(0, 3), {}, wrong, err) && !wrong.discover(err) && !err.empty());

    const auto b = [](uint32_t from, uint32_t to) { return 18u << 26 | ((to - from) * 4 & 0x3FFFFFC); };
    const auto beq = [](uint32_t from, uint32_t to) { return 0x41820000 | (to - from) * 4; };
    // 2 and 5 are known from pointers; 2 branches to 5, and to 7 behind it
    recomp::Program shared;
    const Bytes twoPointers = make_dol({{0, kText, code({kBlr, 0, beq(2, 5), kNop, b(4, 7), kNop, kBlr, kNop, kBlr})}, {7, kData, code({at(2), at(5)})}});
    check("a function that ends where another one starts keeps its branches", wii::load_program(twoPointers, {}, shared, err) && shared.discover(err) &&
                                                                                 shared.entries == std::vector<uint32_t>{at(0), at(2), at(5), at(7)});
    // 2 is known from a pointer; 4 is a jump in the middle of it that nothing reaches
    recomp::Program leftover;
    const Bytes deadJump = make_dol({{0, kText, code({kBlr, 0, beq(2, 5), b(3, 6), b(4, 6), kNop, kNop, kBlr})}, {7, kData, code({at(2)})}});
    check("a jump that nothing reaches does not cut the function around it", wii::load_program(deadJump, {}, leftover, err) && leftover.discover(err) &&
                                                                                 leftover.entries == std::vector<uint32_t>{at(0), at(2)} && leftover.dataWords.count(at(4)));
    // two ways to one jump, with bounds checks for 2 and for 3 entries
    const uint32_t cmplwi = 10u << 26 | 3 << 16, bgt = 0x41810000;
    recomp::Program merged;
    const Bytes twoBounds = make_dol({{0, kText, code({15u << 26 | 5 << 21 | kData >> 16, beq(1, 5), cmplwi | 1, bgt | 4 * (13 - 3), b(4, 7), cmplwi | 2, bgt | 4 * (13 - 6),
                                                       0x5460103A, 0x7D85002E, 0x7D8903A6, 0x4E800420, kBlr, kBlr, kBlr})},
                                      {7, kData, code({at(11), at(12), at(13)})}});
    check("the larger one of two bounds checks counts", wii::load_program(twoBounds, {}, merged, err) && merged.discover(err) && merged.jumpTables.size() == 1 &&
                                                            merged.jumpTables.begin()->second.targets.size() == 3);
    // stores through an address from a variable, and through registers that other instructions changed before
    const auto addressed = [&](std::vector<uint32_t> before, uint32_t store) {
        std::vector<uint32_t> w = {0x3C80CC01, 15u << 26 | 9 << 21 | kData >> 16};  // lis r4, 0xCC01; lis r9
        w.insert(w.end(), before.begin(), before.end());
        const uint32_t a = at((uint32_t)w.size());
        w.push_back(store), w.push_back(kBlr);
        recomp::Program p;
        const bool found = wii::load_program(make_dol({{0, kText, code(w)}, {7, kData, code({0xCC008000})}}), {}, p, err) && p.discover(err);
        const auto h = p.hardware.find(a);
        return std::pair{found && h != p.hardware.end(), h != p.hardware.end() && h->second.pipe()};
    };
    using Found = std::pair<bool, bool>;  // an access to a register, surely to the pipe
    const uint32_t stw = 0x90648000;  // stw r3, -0x8000(r4)
    check("a store to the pipe", addressed({}, stw) == Found{true, true});
    check("a store through a variable with the pipe's address is not sure to go there", addressed({0x80890000}, 0x90640000) == Found{true, false});
    check("a paired load with update changes the address register", addressed({0x1024284C}, stw) == Found{false, false});
    check("a paired store to a register", addressed({0x3884FFFF, 0x38A08001}, 0x1024280E) == Found{true, false});
    check("a string load changes several registers", addressed({0x7C6944AA}, stw) == Found{false, false});

    // functions noted by an earlier run: inside another one, and where a jump table then no longer fits
    const std::string notes = fs::temp_directory_path().string();
    const auto noted = [&](uint32_t word, const Bytes& dol, recomp::Program& p) {
        char line[64];
        snprintf(line, sizeof line, "program x\nfunction %08X from %08X\n", at(word), kText);
        std::ofstream(notes + "/missed.txt", std::ios::binary) << line;
        recomp::read_missed(notes, "x");
        const bool ok = wii::load_program(dol, {}, p, err) && p.discover(err);
        fs::remove(notes + "/missed.txt");
        recomp::read_missed(notes, "");
        return ok;
    };
    recomp::Program within, cut;
    check("a noted function inside another one", noted(2, make_dol({{0, kText, code({kNop, kNop, kNop, kBlr})}, {7, kData, code({1})}}), within) &&
                                                     within.entries == std::vector<uint32_t>{at(0), at(2)});
    check("a noted function that would cut a switch is left out", noted(22, make_switch(3, 3), cut) && cut.entries == p.entries && cut.jumpTables.size() == 1);
    // the module's code before the target of its pointer runs into it
    recomp::Program fallen;
    check("what a relocation points to is a function, even when the code before runs into it",
          wii::load_program(kMain, pack(make_module(kOwn)), fallen, err) && fallen.discover(err) &&
              std::count(fallen.entries.begin(), fallen.entries.end(), guestmap::kModuleBase + 0x8C) == 1);
}

// a Wii disc without encryption and hashes that holds only the game's partition
Bytes make_disc(const Bytes& main, const Bytes& module, bool sums = false) {
    constexpr size_t kPartition = 0x50000, kStart = kPartition + 0x20000;
    Bytes files(0x440);
    const auto header = [&](Bytes& b) {
        const char id[] = "R8PE01";
        for (int i = 0; i < 6; i++) b[(size_t)i] = (uint8_t)id[i];
        put32(b, 0x18, 0x5D1C9EA3);
        b[0x20] = 'x';
    };
    header(files);
    files.resize(0x2440 + 0x20 + 0x20);  // boot, bi2, apploader (empty)
    const size_t mainAt = 0x2800;
    put(files, mainAt, main);
    const size_t fst = (files.size() + 0xFF) & ~(size_t)0xFF, moduleAt = (fst + 0x4FF) & ~(size_t)0x3FF;
    const std::string names = std::string("rel\0relF.bin\0", 13);
    put32(files, fst, 0x01000000), put32(files, fst + 4, 0), put32(files, fst + 8, 3);
    put32(files, fst + 12, 0x01000000), put32(files, fst + 16, 0), put32(files, fst + 20, 3);
    put32(files, fst + 24, 4), put32(files, fst + 28, (uint32_t)(moduleAt >> 2)), put32(files, fst + 32, (uint32_t)module.size());
    put(files, fst + 36, Bytes(names.begin(), names.end()));
    put(files, moduleAt, module);
    put32(files, 0x420, (uint32_t)(mainAt >> 2)), put32(files, 0x424, (uint32_t)(fst >> 2));
    put32(files, 0x428, (uint32_t)(36 + names.size() + 3) >> 2), put32(files, 0x42C, (uint32_t)(36 + names.size() + 3) >> 2);
    files.resize((files.size() + 0x7FFF) & ~(size_t)0x7FFF);
    Bytes table(0x18000);
    if (sums) {  // a whole group of 64 sectors
        Bytes sectors(64 * 0x8000);
        const auto sum = [&](size_t from, size_t size, uint8_t* to) { disc::sha1(&sectors[from], size, to); };
        for (size_t s = 0; s < 64; s++) {
            const size_t at = s * 0x8000, of = s * 0x7C00;
            if (of < files.size()) std::copy(files.begin() + (ptrdiff_t)of, files.begin() + (ptrdiff_t)std::min(files.size(), of + 0x7C00), sectors.begin() + (ptrdiff_t)at + 0x400);
            for (size_t i = 0; i < 31; i++) sum(at + 0x400 * (i + 1), 0x400, &sectors[at + 20 * i]);
        }
        for (size_t s = 0; s < 64; s++)
            for (size_t i = 0; i < 8; i++) sum((s / 8 * 8 + i) * 0x8000, 0x26C, &sectors[s * 0x8000 + 0x280 + 20 * i]);
        for (size_t s = 0; s < 64; s++)
            for (size_t i = 0; i < 8; i++) sum(i * 8 * 0x8000 + 0x280, 0xA0, &sectors[s * 0x8000 + 0x340 + 20 * i]);
        sum(0x340, 0xA0, table.data());
        files = sectors;
    }

    Bytes d(kStart);
    header(d);
    d[0x60] = !sums, d[0x61] = 1;  // no hashes, no encryption
    // two partitions: the update, whose contents were taken out, and the game
    put32(d, 0x40000, 2), put32(d, 0x40004, 0x40020 >> 2);
    put32(d, 0x40020, 0x48000 >> 2), put32(d, 0x40024, 1);
    put32(d, 0x40028, kPartition >> 2), put32(d, 0x4002C, 0);
    const auto partition_header = [&](size_t at) {
        const std::string issuer = "Root-CA00000001-XS00000003";
        put32(d, at, 0x00010001);  // the ticket: signature type and issuer
        put(d, at + 0x140, Bytes(issuer.begin(), issuer.end()));
    };
    partition_header(kPartition);
    put32(d, kPartition + 0x2A4, 0x208), put32(d, kPartition + 0x2A8, 0x2C0 >> 2);
    put32(d, kPartition + 0x2AC, 0x10), put32(d, kPartition + 0x2B0, 0x4E0 >> 2), put32(d, kPartition + 0x2B4, 0x8000 >> 2);
    put32(d, kPartition + 0x2B8, 0x20000 >> 2), put32(d, kPartition + 0x2BC, (uint32_t)(files.size() >> 2));
    put32(d, kPartition + 0x2C0, 0x00010001);
    put16(d, kPartition + 0x2C0 + 0x1DE, 1);  // one content
    put32(d, kPartition + 0x2C0 + 0x1E4 + 12, (uint32_t)files.size());
    put(d, kPartition + 0x8000, table);
    put(d, kStart, files);
    return d;
}

Bytes make_ciso(const Bytes& disc) {
    constexpr uint32_t kBlock = 0x8000;
    Bytes b(0x8000);
    b[0] = 'C', b[1] = 'I', b[2] = 'S', b[3] = 'O', b[5] = kBlock >> 8;
    for (size_t at = 0, i = 0; at < disc.size(); at += kBlock, i++) {
        Bytes block(disc.begin() + (ptrdiff_t)at, disc.begin() + (ptrdiff_t)std::min(disc.size(), at + kBlock));
        block.resize(kBlock);
        if (std::all_of(block.begin(), block.end(), [](uint8_t x) { return !x; })) continue;
        b[8 + i] = 1;
        put(b, b.size(), block);
    }
    return b;
}

// a zip file with stored contents; `flags`: 0x800 says that the names are UTF-8
Bytes make_zip(const std::vector<std::pair<std::string, Bytes>>& files, uint32_t flags = 0) {
    const auto le = [](Bytes& b, uint32_t v, int n) {
        for (int i = 0; i < n; i++) b.push_back((uint8_t)(v >> 8 * i));
    };
    Bytes b, list;
    for (const auto& [name, data] : files) {
        uint32_t crc = ~0u;
        for (uint8_t x : data) {
            crc ^= x;
            for (int i = 0; i < 8; i++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320 : 0);
        }
        crc = ~crc;
        const uint32_t at = (uint32_t)b.size(), size = (uint32_t)data.size(), length = (uint32_t)name.size();
        Bytes common;
        le(common, 10, 2), le(common, flags, 2), le(common, 0, 2), le(common, 0, 4), le(common, crc, 4), le(common, size, 4), le(common, size, 4), le(common, length, 2), le(common, 0, 2);
        le(b, 0x04034B50, 4), put(b, b.size(), common), b.insert(b.end(), name.begin(), name.end()), put(b, b.size(), data);
        le(list, 0x02014B50, 4), le(list, 10, 2), put(list, list.size(), common), le(list, 0, 2), le(list, 0, 4), le(list, 0, 4), le(list, at, 4), list.insert(list.end(), name.begin(), name.end());
    }
    const uint32_t directory = (uint32_t)b.size(), count = (uint32_t)files.size();
    put(b, b.size(), list);
    le(b, 0x06054B50, 4), le(b, 0, 4), le(b, count, 2), le(b, count, 2), le(b, (uint32_t)list.size(), 4), le(b, directory, 4), le(b, 0, 2);
    return b;
}
Bytes make_zip(const std::string& name, const Bytes& data) { return make_zip({{name, data}}); }

// a tar file with one entry, of which only the first bytes are there: the header says that it has `size`
Bytes make_tar(const std::string& name, uint64_t size) {
    Bytes b(1024);
    std::copy(name.begin(), name.end(), b.begin());
    const auto text = [&](size_t at, const char* s) { std::copy(s, s + strlen(s), b.begin() + (ptrdiff_t)at); };
    text(100, "0000644"), text(108, "0000000"), text(116, "0000000"), text(136, "00000000000"), text(148, "        "), text(257, "ustar"), text(263, "00");
    b[124] = 0x80;  // not in octal digits
    for (int i = 0; i < 8; i++) b[135 - i] = (uint8_t)(size >> 8 * i);
    b[156] = '0';
    unsigned sum = 0;
    for (size_t i = 0; i < 512; i++) sum += b[i];
    char digits[8];
    snprintf(digits, sizeof digits, "%06o", sum);
    text(148, digits), b[154] = 0;
    return b;
}

Bytes locked(Bytes zip) {
    const Bytes entry = {'P', 'K', 1, 2};
    zip[6] |= 1;
    *(std::search(zip.begin(), zip.end(), entry.begin(), entry.end()) + 8) |= 1;
    return zip;
}

// the files of one game find each other by their names
void name_tests(const std::string& folder) {
    namespace fs = std::filesystem;
    const auto names = [&](const Bytes& archive) {
        const std::string path = folder + "/names", to = folder + "/names-work";
        fs::create_directories(to);
        std::ofstream(path, std::ios::binary).write((const char*)archive.data(), (std::streamsize)archive.size());
#ifdef _WIN32
        const int fd = open(path.c_str(), O_RDONLY | O_BINARY);
#else
        const int fd = open(path.c_str(), O_RDONLY);
#endif
        std::string all = unpack(fd, to);
        close(fd);
        std::set<std::string> found;
        for (const auto& f : fs::recursive_directory_iterator(to))
            if (f.is_regular_file()) found.insert(f.path().lexically_relative(to).generic_string());
        for (const std::string& f : found) all += f + "|";
        fs::remove_all(to);
        return all;
    };
    const Bytes some(100, 'x');
    const std::string two = "_/code/htk.bin|_/content/hif_000000.nfs|", apart = "_e_/code/htk.bin|_e_/content/hif_000000.nfs|";  // a Mac takes the accent off its letter
    const auto game = [&](const std::string& outer, uint32_t flags) { return make_zip({{outer + "/content/hif_000000.nfs", some}, {outer + "/code/htk.bin", some}}, flags); };
    for (const uint32_t flags : {0u, 0x800u}) {
        const std::string is = names(game("\u30de\u30ea\u30aa\u00e9", flags));
        check("the files of a game stay together under Japanese names: " + is, is == two || is == apart);
    }
    std::string is = names(game("\x83\x7c\x83\x50", 0));
    check("old Japanese names, with a letter that Windows does not allow: " + is, is == "_P/code/htk.bin|_P/content/hif_000000.nfs|");
    std::string longest;
    for (int i = 0; i < 90; i++) longest += "\u30de";
    is = names(make_zip({{longest + ".iso", some}, {"a:b?.iso", some}, {"\u30ea.iso", some}, {"../c.iso", some}}));
    check("names that are long, not allowed, the same or unsafe: " + is, is == "3/_.iso|_.iso|a_b_.iso|");
}

// why a good archive can't be used is not that it is damaged
void why_tests(const std::string& folder, const Bytes& disc) {
    const auto says = [&](const Bytes& archive) {
        const std::string path = folder + "/why";
        std::ofstream(path, std::ios::binary).write((const char*)archive.data(), (std::streamsize)archive.size());
        std::string file = path, err, why;
        bool other = false;
        const bool open = disc::open_game(file, folder + "/why-work", err, other, nullptr, nullptr, &why) != nullptr;
        const std::string checked = disc::check(path, folder + "/why-work", [](uint64_t, uint64_t) { return true; }).why;
        if (open || other || (checked != why && (checked != "game_unreadable" || !why.empty()) && !checked.starts_with("space "))) return "not the same: " + why + ", " + checked;
        return why;
    };
    constexpr uint64_t kHuge = 1ull << 50;
    for (const Bytes& archive : {make_tar("game.iso", kHuge), make_zip("game.tar", make_tar("game.iso", kHuge))}) {
        const std::string why = says(archive);
        unsigned long long need = 0, free = 0;
        check("no room for what is in an archive: " + why, sscanf(why.c_str(), "space %llu %llu", &need, &free) == 2 && need > kHuge && free < need);
    }
    for (const Bytes& archive : {locked(make_zip("game.iso", disc)), make_zip("game.zip", locked(make_zip("game.iso", disc)))}) check("an archive with a password", says(archive) == "game_locked");
    check("one without a disc image", says(make_zip("note.txt", Bytes(5000, 'x'))).empty());
}

void kept_tests(const std::string& folder, const std::string& packed, const std::string& other, const std::string& plain) {
    const std::string work = folder + "/work";
    std::string err, first = packed, second = packed, third = packed;
    const auto folders = [&] { return std::distance(fs::directory_iterator(work), {}); };
    const auto image = disc::open_any(first, work, err);
    check("a packed image is unpacked", image && first.starts_with(work + "/") && folders() == 1);
    if (!image) return;
    const auto written = fs::file_time_type::clock::now() - std::chrono::hours(1);
    fs::last_write_time(first, written);
    const auto again = disc::open_any(second, work, err);
    check("and not again while it is used", again && second == first && fs::last_write_time(first) == written);
    std::vector<uint8_t> a, b;
    const auto reads = [&](const auto& of, Bytes& to) {
        const auto disc = of ? of->partition(err) : nullptr;
        return disc && disc->file("rel/relF.bin", to);
    };
    check("both can read it", reads(image, a) && reads(again, b) && a == b && !a.empty());
    fs::create_directories(work + "/unfinished/0");  // left over from a process that was ended meanwhile
    fs::copy_file(first, work + "/unfinished/0/game.iso");
    fs::resize_file(first, fs::file_size(first) - 1);
    const auto whole = disc::open_any(third, work, err);
    check("one that is not whole any more is unpacked again", whole && third == first && fs::last_write_time(first) != written && folders() == 1);
#ifndef _WIN32
    const int unread = open(packed.c_str(), O_WRONLY);  // every read of it fails, as on a drive that has gone
    std::string failing = "fd:" + std::to_string(unread);
    check("an archive that can't be read leaves the unpacked image alone", !disc::open_any(failing, work, err) && fs::exists(first));
    close(unread);
#endif
    std::string next = other;
    check("another archive takes its place", disc::open_any(next, work, err) && next != first && !fs::exists(first) && folders() == 1);
    std::string inside = next;
    check("the unpacked image can be opened itself", disc::open_any(inside, work, err) && fs::exists(next));
    std::string alone = plain;
    check("an image that is not packed gives the space back", disc::open_any(alone, work, err) && alone == plain && !fs::exists(work));
}

void check_tests(const std::string& folder) {
    const Bytes module = pack(make_module(kOwn));
    const auto look = [&](const Bytes& disc) {
        const std::string path = folder + "/checked.iso";
        std::ofstream(path, std::ios::binary).write((const char*)disc.data(), (std::streamsize)disc.size());
        return disc::check(path, "", [](uint64_t, uint64_t) { return true; });
    };
    const disc::Checked plain = look(make_disc(kMain, module));
    check("a disc without checksums can only be read", plain.whole && !plain.sums);
    Bytes disc = make_disc(kMain, module, true);
    const disc::Checked good = look(disc);
    check("a disc with checksums is whole " + good.part, good.whole && good.sums);
    const auto unused = disc.end() - 8 * 0x8000;
    std::fill(unused, unused + 0x8000, (uint8_t)0);
    check("parts that no file uses may be left out", look(disc).whole);
    const auto at = std::search(disc.begin() + 0x70000, disc.end(), module.begin(), module.end());
    if (at != disc.end()) at[5] ^= 1;
    const disc::Checked bad = look(disc);
    check("one wrong bit is found: " + bad.part, at != disc.end() && !bad.whole && bad.sums && bad.part == "rel/relF.bin");
    check("it can be stopped", disc::check(folder + "/checked.iso", "", [](uint64_t, uint64_t) { return false; }).stopped);
    const disc::Checked none = disc::check(folder + "/missing.iso", folder + "/check", [](uint64_t, uint64_t) { return true; });
    check("a file that is not there is not called damaged: " + none.why, !none.whole && !none.stopped && none.part.empty() && !none.why.empty());
    const Bytes zip = make_zip("game.iso", make_disc(kMain, module));
    std::ofstream(folder + "/checked.zip", std::ios::binary).write((const char*)zip.data(), (std::streamsize)zip.size());
    int asked = 0;
    const disc::Checked unpacking = disc::check(folder + "/checked.zip", folder + "/check", [&](uint64_t, uint64_t) { return asked++, false; });
    check("it can be stopped while an archive is unpacked", unpacking.stopped && asked == 1 && unpacking.why.empty() && !fs::exists(folder + "/check"));
    const disc::Checked packed = disc::check(folder + "/checked.zip", folder + "/check", [](uint64_t, uint64_t) { return true; });
    check("one in an archive is read", packed.whole && packed.why.empty());
}

void disc_tests(const std::string& folder) {
    const Bytes module = pack(make_module(kOwn)), disc = make_disc(kMain, module);
    const auto save = [&](const std::string& name, const Bytes& b) {
        std::ofstream(folder + "/" + name, std::ios::binary).write((const char*)b.data(), (std::streamsize)b.size());
        return folder + "/" + name;
    };
    const auto opens = [&](std::string path, recomp::Program& p, std::string& why) {
        bool other = false;
        why.clear();
        const auto game = disc::open_game(path, folder + "/work", why, other);
        Bytes main, packed;
        return game && disc::read_program(*game, main, packed, why) && wii::load_program(main, packed, p, why) && p.discover(why);
    };
    const std::pair<const char*, Bytes> kinds[] = {{"game.iso", disc}, {"game.ciso", make_ciso(disc)}, {"iso.zip", make_zip("a folder/game.iso", disc)},
                                                   {"letters.zip", make_zip("\u30de\u30ea\u30aa \u00e9.iso", disc)}, {"old letters.zip", make_zip("\x83\x7d\x83\x8a\x83\x49.iso", disc)},
                                                   {"zip.zip", make_zip("game.zip", make_zip("game.ciso", make_ciso(disc)))}};
    std::string id;
    for (auto& [name, bytes] : kinds) {
        const std::string path = save(name, bytes);
        std::string err;
        recomp::Program p;
        const bool ok = opens(path, p, err);
        check(std::string("the program is read from ") + name + " " + err, ok && p.areas.size() == 2 && p.word(kText + 4) == kBlr);
        if (id.empty()) id = p.sha256;
        check("and is the same one", p.sha256 == id && id.size() == 64);
    }
    std::string err, note = save("note.txt", Bytes(5000, 'x'));
    check("another file is refused", !disc::open_any(note, folder + "/work", err) && !err.empty());
    std::string none = save("none.zip", make_zip("note.txt", Bytes(5000, 'x')));
    check("an archive without a disc image is refused", !disc::open_any(none, folder + "/work", err) && !err.empty());
    Bytes cut = kinds[2].second;
    cut.resize(cut.size() / 2);
    std::string half = save("cut.zip", cut);
    check("an archive that ends too early is refused", !disc::open_any(half, folder + "/work", err) && !err.empty());
    check("nothing unpacked stays when no disc image is found", !fs::exists(folder + "/work"));
    name_tests(folder);
    why_tests(folder, disc);
    kept_tests(folder, save("again.zip", kinds[5].second), save("other.zip", make_zip("game.iso", disc)), save("plain.iso", disc));
    std::string lost = folder + "/missing.iso";
    check("a missing file is refused", !disc::open_any(lost, folder + "/work", err) && !err.empty());
    recomp::Program p;
    check("a disc whose module is empty is refused", !opens(save("empty.iso", make_disc(kMain, {})), p, err) && !err.empty());
    bool refused = true;
    for (size_t n = 0; n < disc.size() - 0x4000; n += 0x3000)
        refused &= !opens(save("cut.iso", Bytes(disc.begin(), disc.begin() + (ptrdiff_t)n)), p, err) && !err.empty();
    check("disc images that end too early are refused", refused);
    // whatever is damaged: an error or a program, but no crash
    unsigned random = 1, opened = 0;
    for (int i = 0; i < 300; i++) {
        Bytes damaged = i & 1 ? kinds[1].second : disc;
        for (int k = 0; k < 40; k++) {
            random = random * 1103515245 + 12345;
            const size_t at = (random >> 8) % 0x3000;  // both containers hold the game's data at their end
            damaged[damaged.size() - 0x8000 + at] = (uint8_t)(random >> 3);
            if (k < 2) damaged[(random >> 9) % 0x64] = (uint8_t)(random >> 3);
        }
        recomp::Program p;
        opened += opens(save("damaged.iso", damaged), p, err);
    }
    check("damaged disc images do no harm (" + std::to_string(opened) + " of 300 still opened)", opened < 300);
}

// one file, as large as its table says
struct OneFile final : disc::Partition {
    explicit OneFile(uint32_t size) {
        Bytes table(12 * 2);
        put32(table, 0, 1u << 24), put32(table, 8, 2), put32(table, 16, 0x10000), put32(table, 20, size);
        table.insert(table.end(), {'a', 0});
        std::string err;
        laid_out = lay_out(Bytes(0x440), table, 0, 0, err);
    }
    bool read_part(uint64_t, const Part&, uint32_t, uint32_t, uint8_t*) override { return true; }
    bool laid_out;
};

void table_tests() {
    Bytes out;
    OneFile small(100), damaged(0xF0000000);
    check("a file is read whole", small.laid_out && small.file("a", out) && out.size() == 100);
    check("one of a size that no file of a disc has is refused", damaged.laid_out && !damaged.file("a", out) && out.size() == 100);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: loader_test NEW_FOLDER\n");
        return 2;
    }
    fs::create_directories(argv[1]);
    module_tests();
    finder_tests();
    table_tests();
    disc_tests(argv[1]);
    check_tests(argv[1]);
    return g_failed ? 1 : 0;
}
