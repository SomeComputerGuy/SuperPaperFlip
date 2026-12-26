// SPDX-License-Identifier: MPL-2.0
// The console below the game, tried out without a game: the state at the start.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "disc/partition.h"
#include "guest_map.h"
#include "recomp_table.h"
#include "runtime.h"
#include "system/boot.h"
#include "system/settings.h"

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;

void log_msg(const char* format, ...) { (void)format; }
void fatal(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
    exit(1);
}

static int g_failed = 0;
static void check(bool ok, const std::string& what) {
    printf("%s %s\n", ok ? "ok    " : "FAILED", what.c_str());
    g_failed += !ok;
}

// the entries of a SYSCONF file as the console's library reads them: by the list of offsets at the start
static std::map<std::string, Bytes> read_sysconf(const Bytes& f) {
    std::map<std::string, Bytes> items;
    const auto be16 = [&](size_t at) { return (size_t)f.at(at) << 8 | f.at(at + 1); };
    if (f.size() != 0x4000 || memcmp(f.data(), "SCv0", 4) || memcmp(&f[0x3FFC], "SCed", 4)) return items;
    for (size_t i = 0; i < be16(4); i++) {
        size_t at = be16(6 + 2 * i);
        const int type = f.at(at) >> 5, name = (f.at(at) & 31) + 1;
        const std::string key((const char*)&f.at(at + 1), name);
        at += 1 + name;
        size_t size = type == 1 ? be16(at) + 1 : type == 2 ? f.at(at) + 1u : type == 3 || type == 7 ? 1 : type == 4 ? 2 : 4;
        at += type == 1 ? 2 : type == 2 ? 1 : 0;
        items[key] = Bytes(f.begin() + at, f.begin() + at + size);
        if (at + size != be16(6 + 2 * (i + 1))) return {};  // the next one, or the end of all, comes right behind
    }
    return items;
}

static void settings_files() {
    using namespace console;
    Settings s;
    s.language = 4, s.wide = false, s.progressive = true, s.sound = 2;
    const auto items = read_sysconf(make_sysconf(s, Region::Europe));
    const auto one = [&](const char* name) { const auto it = items.find(name); return it != items.end() && it->second.size() == 1 ? it->second[0] : -1; };
    check(items.size() == 15 && one("IPL.LNG") == 4 && one("IPL.AR") == 0 && one("IPL.PGS") == 1 && one("IPL.SND") == 2 && one("IPL.E60") == 1,
          "SYSCONF holds the settings");
    check(items.count("BT.DINF") && items.at("BT.DINF").size() == 0x461 && items.at("BT.SENS") == Bytes({0, 0, 0, 3}), "SYSCONF holds arrays and numbers of 4 bytes");
    for (const auto& [region, area] : {std::pair(Region::Japan, "AREA=JPN\r\n"), {Region::America, "AREA=USA\r\n"}, {Region::Europe, "AREA=EUR\r\n"}, {Region::Korea, "AREA=KOR\r\n"}}) {
        const Bytes file = make_setting_txt(region);
        std::string text;
        uint32_t key = 0x73B5DBFA;
        for (uint8_t c : file) text += (char)(c ^ (key & 0xFF)), key = key << 1 | key >> 31;
        check(file.size() == 0x100 && text.starts_with(area) && text.find("\r\nVIDEO=") != std::string::npos, std::string("setting.txt says ") + std::string(area, 8));
    }
}

static void put32(Bytes& b, size_t at, uint32_t v) {
    if (b.size() < at + 4) b.resize(at + 4);
    for (int i = 0; i < 4; i++) b[at + i] = (uint8_t)(v >> (24 - 8 * i));
}

// a small disc: a file of an odd length in a folder, and one behind it
static void make_disc(const std::string& folder) {
    fs::create_directories(folder + "/sys");
    fs::create_directories(folder + "/files/setup");
    const auto save = [&](const std::string& name, const Bytes& b) { std::ofstream(folder + "/" + name, std::ios::binary).write((const char*)b.data(), b.size()); };
    Bytes boot(0x440), table;
    memcpy(boot.data(), "R8PP01", 6);
    put32(boot, 0x420, 0x8000 >> 2);
    put32(boot, 0x424, 0x9000 >> 2);
    const std::string names("\0setup\0odd.dat\0next.dat\0", 24);
    const uint32_t entries[][3] = {{0x01000000, 0, 4}, {0x01000001, 0, 3}, {7, 0x10000 >> 2, 37}, {15, 0x10040 >> 2, 4}};
    for (const auto& e : entries) for (uint32_t v : e) put32(table, table.size(), v);
    table.insert(table.end(), names.begin(), names.end());
    put32(boot, 0x428, (uint32_t)(table.size() + 3) >> 2);
    Bytes metadata(0x200);
    metadata[0x18B] = 21;
    save("sys/boot.bin", boot), save("sys/bi2.bin", Bytes(0x2000)), save("sys/apploader.img", Bytes(0x100));
    save("sys/main.dol", Bytes(0x100, 0xDD)), save("sys/fst.bin", table), save("tmd.bin", metadata);
    save("files/setup/odd.dat", Bytes(37, 0xAA)), save("files/next.dat", Bytes(4, 0xBB));
}

static void start_state(const std::string& folder) {
    make_disc(folder);
    std::string err;
    const auto disc = disc::open_folder(folder, err);
    check(disc != nullptr, "an unpacked disc opens " + err);
    if (!disc) return;
    Bytes got(0x60, 0xFF), want(0x60);
    std::fill(want.begin(), want.begin() + 5, 0xAA);
    std::fill(want.begin() + 0x20, want.begin() + 0x24, 0xBB);
    check(disc->read(0x10020, 0x60, got.data()) && got == want, "zeros between the end of a file and the next one");
    check(disc->read(0x8000, 0x60, got.data()) && got == Bytes(0x60, 0xDD), "the main program at its place on the disc");

    recomp::Program program;
    program.add({0x80004000, true, Bytes(32, 0x11)});
    program.add({0x81800000, true, Bytes(32, 0x22)});
    check(console::load_start_state(program, *disc, err), "the state at the start " + err);
    const uint32_t end = ld32(0x80000034), table = ld32(0x80000038);
    check(ld32(0x80000000) == 0x52385050 && ld32(0x80000020) == 0x0D15EA5E && ld32(0x80003140) == 0x00150A00, "values in low memory");
    check(end == table && ld32(0x80003110) == end && end + ld32(0x8000003C) <= console::kHandlerStackTop - console::kHandlerStackSize && ld32(table + 8) == 4,
          "the file table lies below the stack for interrupts, the game's memory below both");
    check(ld32(0x80004000) == 0x11111111 && ld32(0x81800000) == 0, "the main program is loaded, the module is not");
    Bytes boot(0x440);
    memcpy(boot.data(), "RMCP01", 6);
    std::ofstream(folder + "/sys/boot.bin", std::ios::binary).write((const char*)boot.data(), boot.size());
    const auto other = disc::open_folder(folder, err);
    check(!other || !console::load_start_state(program, *other, err), "another game is refused: " + err);
}

int main(int argc, char** argv) {
    if (argc != 2) return fprintf(stderr, "usage: system_test NEW_FOLDER\n"), 2;
    if (!mem::init()) return printf("no room for the console's memory\n"), 1;
    settings_files();
    start_state(argv[1]);
    printf("%s\n", g_failed ? "FAILED" : "all ok");
    return g_failed != 0;
}
