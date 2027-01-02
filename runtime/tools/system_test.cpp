// SPDX-License-Identifier: MPL-2.0
// The console below the game, tried out without a game: the state at the start, the clock, interrupts, threads, and the
// answers of the devices.
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <semaphore>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "art/look.h"
#include "disc/partition.h"
#include "guest_map.h"
#include "gx/pipe.h"
#include "hardware.h"
#include "recomp/interpreter.h"
#include "recomp_table.h"
#include "runtime.h"
#include "system/arithmetic.h"
#include "system/aside.h"
#include "system/boot.h"
#include "system/clock.h"
#include "system/disc_reader.h"
#include "system/ios.h"
#include "system/machine.h"
#include "system/natives.h"
#include "system/own_words.h"
#include "system/settings.h"
#include "system/state.h"
#include "system/threads.h"
#include "system_test.h"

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
void check(bool ok, const std::string& what) {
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
static void make_disc(const std::string& folder, uint32_t next = 0x10040) {
    fs::create_directories(folder + "/sys");
    fs::create_directories(folder + "/files/setup");
    const auto save = [&](const std::string& name, const Bytes& b) { std::ofstream(folder + "/" + name, std::ios::binary).write((const char*)b.data(), b.size()); };
    Bytes boot(0x440), table;
    memcpy(boot.data(), "R8PP01", 6);
    put32(boot, 0x420, 0x8000 >> 2);
    put32(boot, 0x424, 0x9000 >> 2);
    const std::string names("\0setup\0odd.dat\0next.dat\0", 24);
    const uint32_t entries[][3] = {{0x01000000, 0, 4}, {0x01000001, 0, 3}, {7, 0x10000 >> 2, 37}, {15, next >> 2, 4}};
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
    check(disc->read(0x10020, 0x20, got.data()) && disc->read(0x10040, 0x40, got.data() + 0x20) && got == want, "zeros between the end of a file and the next one");
    make_disc(folder, 0x10028);  // as in a rebuilt image
    const auto close = disc::open_folder(folder, err);
    check(close && close->read(0x10020, 0x20, got.data()) && std::equal(got.begin(), got.begin() + 0x20, want.begin()), "and when the next one is close");
    check(close && close->read(0x10028, 4, got.data()) && got[0] == 0xBB, "which is read, too");
    make_disc(folder);
    std::string bad;
    fs::resize_file(folder + "/files/setup/odd.dat", 36);
    check(!disc::open_folder(folder, err, &bad) && bad == "files/setup/odd.dat", "a file that is too short is named: " + bad);
    fs::remove(folder + "/files/setup/odd.dat");
    check(!disc::open_folder(folder, err, &bad) && bad == "files/setup/odd.dat", "one that is missing, too: " + bad);
    fs::remove(folder + "/sys/main.dol");
    check(!disc::open_folder(folder, err, &bad) && bad == "sys/main.dol", "and the main program: " + bad);
    make_disc(folder);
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

// ---- a console without a game: `Cpu` stands for the code that runs

constexpr uint32_t kCode = 0x80010000, kData = 0x80100000;
std::vector<std::pair<char, uint64_t>> g_happened;

Cpu new_console(uint32_t field_ticks) {
    using namespace console;
    memset(ppc_ptr(0x80000000), 0, 0x200000);
    machine = Machine();
    machine.addresses = {kCode + 0x100, kCode + 0x200, kData, kData + 4, kData + 8, kData + 12, kData + 0x100, kData + 0x300, kData + 16};
    g_ppc_waiting = 0;
    g_happened.clear();
    Cpu c{};
    c.r[1] = 0x80180000;
    clock_start(&c);
    set_handler(Event::Timer, [](Cpu* c, uint64_t) { timer_ran_out(c); });
    video_start(&c, field_ticks, false);
    sound_start();
    graphics_start();
    ios_start(nullptr, 0x52385050);
    return c;
}

static void put_code(uint32_t at, std::initializer_list<uint32_t> words) {
    for (uint32_t w : words) st32(at, w), at += 4;
}

static void clock_and_registers() {
    using namespace console;
    Cpu c = new_console();
    set_handler(Event::Drawn, [](Cpu* c, uint64_t at) {
        g_happened.push_back({'d', at});
        if (g_happened.size() < 6) schedule(c, Event::Drawn, at + 300);
    });
    set_handler(Event::SoundMail, [](Cpu*, uint64_t at) { g_happened.push_back({'s', at}); });
    schedule(&c, Event::Drawn, 100);
    schedule(&c, Event::SoundMail, 700);
    c.budget -= 250 * (int32_t)kWorkPerTick;  // work until 250
    const bool kept = now(&c) == 250;
    run_events(&c);
    const bool first = g_happened == decltype(g_happened){{'d', 100}} && now(&c) == 250;
    skip_to_next(&c);
    const bool skipped = now(&c) == 400;
    look(&c, 700);
    run_events(&c);
    check(kept && first && skipped && g_happened == decltype(g_happened){{'d', 100}, {'d', 400}, {'s', 700}, {'d', 700}, {'d', 1000}} && now(&c) == 1100,
          "events happen in order and at their time, however late the code looks");

    c = new_console();
    c.msr = 0;
    ppc_mtspr(&c, 22, 5000, 0);
    look(&c, 1000);
    const uint32_t left = ppc_mfspr(&c, 22, 0);
    const bool quiet = !g_ppc_waiting;
    ppc_mtspr(&c, 22, 0xFFFFFFF0, 0);
    ppc_clock(&c);
    check(left > 3900 && left < 4001 && quiet && g_ppc_waiting, "the processor's timer counts down; set below zero, it reports at once");
    ppc_mtspr(&c, 285, 7, 0), ppc_mtspr(&c, 284, 0, 0);
    check(ppc_timebase(&c) >> 32 == 7, "the time base can be set");
    for (uint32_t i = 0; i < 64; i++) st8(kData + 0x1000 + i, (uint8_t)i);
    ppc_mtspr(&c, 922, 0x00101000, 0), ppc_mtspr(&c, 923, 0xE0000100 | 2 << 2 | 0x10 | 2, 0);
    ppc_mtspr(&c, 922, 0x00102000, 0), ppc_mtspr(&c, 923, 0xE0000100 | 2 << 2 | 2, 0);
    check(ld32(0xE0000104) == 0x04050607 && !memcmp(ppc_ptr(kData + 0x2000), ppc_ptr(kData + 0x1000), 64) && ld32(kData + 0x2040) == 0, "copies to and from the locked cache");

    for (const uint32_t field : {1013512u, 506756u}) {
        c = new_console(field);
        register_write(&c, 0xCC002030, 0x10010001, 4);
        register_write(&c, 0xCC003004, 0x100, 4);
        for (int i = 0; i < 10; i++) skip_to_next(&c), run_events(&c);
        check(now(&c) == 10ull * field && machine.video.fields == 10 && register_read(&c, 0xCC003000, 4) & 0x100 && g_ppc_waiting, "retraces every " + std::to_string(field) + " ticks");
    }

    c = new_console(1u << 30);
    register_write(&c, 0xCD006C00, 0x40, 4);  // 32 kHz
    register_write(&c, 0xCC005036, 0x8000 | 24, 2);
    unsigned blocks = 0;
    for (; blocks < 1000; blocks++) skip_to_next(&c), run_events(&c);
    check(now(&c) == blocks * (24ull * 8 * 1686 * 9 / 8), "sound is taken at the console's exact rate");
}

// Two requests are answered one after the other: the second answer waits until the first has been taken.
static void requests() {
    using namespace console;
    Cpu c = new_console();
    nand::clear();
    nand::add_folder("/tmp");
    nand::add("/shared2/sys/SYSCONF", Bytes(100, 0x5A));
    const auto send = [&](uint32_t at, std::initializer_list<uint32_t> words) {
        put_code(at, words);
        register_write(&c, 0xCD000000, at & 0x3FFFFFFF, 4);
        register_write(&c, 0xCD000004, 0x31, 4);
        register_write(&c, 0xCD000004, 0x32, 4);  // seen that it was taken
    };
    const auto wait = [&] { skip_to_next(&c), run_events(&c); };
    strcpy((char*)ppc_ptr(kData), "/shared2/sys/SYSCONF");
    strcpy((char*)ppc_ptr(kData + 0x40), "/no/such/file");
    register_write(&c, 0xCD000034, 0x40000000, 4);
    send(kData + 0x100, {1, 0, 0, kData & 0x3FFFFFFF, 1});
    send(kData + 0x140, {1, 0, 0, (kData + 0x40) & 0x3FFFFFFF, 1});
    wait(), wait();
    const bool one = register_read(&c, 0xCD000008, 4) == ((kData + 0x100) & 0x3FFFFFFF) && ld32(kData + 0x100) == 8 && ld32(kData + 0x140) == 1;
    register_write(&c, 0xCD000030, 0x40000000, 4);
    register_write(&c, 0xCD000004, 0x34, 4);
    const uint32_t file = ld32(kData + 0x104);
    check(one && register_read(&c, 0xCD000008, 4) == ((kData + 0x140) & 0x3FFFFFFF) && (int32_t)file >= 0 && (int32_t)ld32(kData + 0x144) == nand::kMissing,
          "requests are answered one at a time, in order");
    register_write(&c, 0xCD000004, 0x34, 4);
    send(kData + 0x100, {3, 0, file, (kData + 0x1000) & 0x3FFFFFFF, 200});
    wait();
    check(ld32(kData + 0x104) == 100 && ld32(kData + 0x1000) == 0x5A5A5A5A && ld32(kData + 0x1000 + 100) == 0, "a file is read to its end");

    const auto path = [](const char* p) { memset(ppc_ptr(kData + 0x200), 0, 80), strcpy((char*)ppc_ptr(kData + 0x206), p), strcpy((char*)ppc_ptr(kData + 0x300), p); return kData + 0x200; };
    const auto status = [&](const char* p) { path(p); return nand::control(6, kData + 0x300, kData + 0x400, 0x4C); };
    bool files = nand::control(9, path("/tmp/a"), 0, 0) == 0 && nand::control(9, path("/tmp/a"), 0, 0) == nand::kExists && nand::control(9, path("/none/a"), 0, 0) == nand::kMissing;
    files &= nand::control(3, path("/tmp/folder"), 0, 0) == 0 && nand::control(9, path("/tmp/folder/b"), 0, 0) == 0 && status("/tmp/folder/b") == 0;
    path("/tmp");
    st32(kData + 0x500, 10);
    files &= nand::control(4, {{kData + 0x300, 64}, {kData + 0x500, 4}}, {{kData + 0x600, 130}, {kData + 0x700, 4}}) == 0 && ld32(kData + 0x700) == 2 && !strcmp((const char*)ppc_ptr(kData + 0x600), "a");
    path("/tmp/folder");
    files &= nand::control(7, kData + 0x300, 0, 0) == 0 && status("/tmp/folder/b") == nand::kMissing && status("/tmp/a") == 0;
    check(files, "making, finding, listing and deleting files");
    const auto rename = [&](const char* from, const char* to) {
        memset(ppc_ptr(kData + 0x300), 0, 128), strcpy((char*)ppc_ptr(kData + 0x300), from), strcpy((char*)ppc_ptr(kData + 0x340), to);
        return nand::control(8, kData + 0x300, 0, 0);
    };
    nand::add("/tmp/one/two/file", Bytes(3, 1)), nand::add("/tmp/b", Bytes(5, 2));
    files = rename("/tmp/one", "/tmp/other") == 0 && nand::find("/tmp/other/two/file") && !nand::find("/tmp/one/two/file") && status("/tmp/other/two") == 0 && status("/tmp/one") == nand::kMissing;
    files &= rename("/tmp/b", "/tmp/a") == 0 && nand::find("/tmp/a")->size() == 5 && !nand::find("/tmp/b") && rename("/tmp/b", "/tmp/c") == nand::kMissing && rename("/tmp/a", "/none/a") == nand::kMissing;
    files &= rename("/tmp/other", "/tmp/other/two/deep") < 0 && nand::find("/tmp/other/two/file");
    check(files, "renaming files and folders");
}

// A disc with one file, of which the next `broken` reads fail.
struct Disc final : disc::Partition {
    static constexpr uint64_t kFile = 0x10000;
    explicit Disc(uint32_t size, uint8_t with = 0, const char* name = "file") : with(with) { parts_[kFile] = {name, size}; }
    bool read_part(uint64_t, const Part&, uint32_t from, uint32_t size, uint8_t* to) override {
        if (broken && broken--) return false;
        if (slow) std::this_thread::sleep_for(std::chrono::milliseconds(slow.exchange(0)));
        for (uint32_t i = 0; i < size; i++) to[i] = (uint8_t)(from + i + with);
        return true;
    }
    const uint8_t with;
    std::atomic<int> broken{0}, slow{0};
};

static void lost_disc() {
    using namespace console;
    Cpu c = new_console();
    Disc disc(0x200);
    disc.tries_again = true;
    ios_start(&disc, 0x52385050);
    strcpy((char*)ppc_ptr(kData), "/dev/di");
    const auto send = [&](uint32_t at, std::initializer_list<uint32_t> words) {
        put_code(at, words);
        register_write(&c, 0xCD000000, at & 0x3FFFFFFF, 4);
        register_write(&c, 0xCD000004, 0x31, 4);
        register_write(&c, 0xCD000004, 0x32, 4);
    };
    const auto taken = [&] { register_write(&c, 0xCD000004, 0x34, 4); };
    const auto wait = [&] { skip_to_next(&c), run_events(&c); };
    send(kData + 0x100, {1, 0, 0, kData & 0x3FFFFFFF, 0});
    wait();
    const uint32_t drive = ld32(kData + 0x104);
    taken();
    // 0x20 bytes from `from` of the file to kData + to
    const auto ask = [&](uint32_t at, uint32_t from, uint32_t to) {
        put_code(at + 0x40, {0x71000000, 0x20, (uint32_t)(Disc::kFile + from) >> 2});
        send(at, {6, 0, drive, 0x71, (at + 0x40) & 0x3FFFFFFF, 0x20, (kData + to) & 0x3FFFFFFF, 0x20});
    };
    const auto has = [&](uint32_t to, uint8_t first) {
        for (uint32_t i = 0; i < 0x20; i++) if (ld8(kData + to + i) != (uint8_t)(first + i)) return false;
        return true;
    };
    disc.broken = 1;
    ask(kData + 0x200, 0x40, 0x1000);
    for (int i = 0; i < 4 && ld32(kData + 0x200) != 8; i++) wait();
    check(ld32(kData + 0x200) == 8 && ld32(kData + 0x204) == 1 && has(0x1000, 0x40) && !disc_reader::lost(), "a read that fails once is tried again");
    taken();

    disc.broken = 1000;
    ask(kData + 0x200, 0x60, 0x1100), ask(kData + 0x300, 0x80, 0x1200);
    const uint64_t before = now(&c);
    for (int i = 0; i < 40; i++) wait();
    check(disc_reader::lost() && ld32(kData + 0x200) == 6 && ld32(kData + 0x300) == 6 && now(&c) - before < kTicksPerSecond, "while the drive is gone, the requests stay open");
    Disc still(0x200), back(0x200);
    still.broken = 1;
    check(!disc_reader::can_read(still) && disc_reader::can_read(back), "a copy with the same fault is told from one that can be read");
    const bool other = disc.renew(std::make_unique<Disc>(0x204)), same = disc.renew(std::make_unique<Disc>(0x200, 1));
    check(!other && same, "only a disc with the same files takes its place");
    disc_reader::again();
    for (int i = 0; i < 40 && (ld32(kData + 0x200) != 8 || ld32(kData + 0x300) != 8); i++) wait(), taken();
    check(ld32(kData + 0x200) == 8 && ld32(kData + 0x300) == 8 && has(0x1100, 0x61) && has(0x1200, 0x81) && !disc_reader::lost(), "and the game gets what it asked for when the drive is back");
    taken();

    Disc hangs(0x200);
    hangs.slow = 300;
    ios_start(&hangs, 0x52385050);
    const auto longest = std::exchange(disc_reader::g_longest, std::chrono::milliseconds(20));
    std::vector<uint8_t> got(0x20);
    disc_reader::ask(Disc::kFile, 0x20);
    const bool early = disc_reader::take(Disc::kFile, 0x20, got.data()), gone = disc_reader::lost();
    disc_reader::g_longest = longest;
    disc_reader::again();
    check(!early && gone && disc_reader::take(Disc::kFile, 0x20, got.data()) && got[5] == 5, "a drive that does not answer counts as gone, and its answer is still taken later");

    hangs.slow = 200;
    disc_reader::g_until = [] { return std::chrono::steady_clock::now(); };
    disc_reader::ask(Disc::kFile, 0x20);
    const bool waited = disc_reader::take(Disc::kFile, 0x20, got.data()), still_there = !disc_reader::lost();
    disc_reader::g_until = nullptr;
    check(!waited && still_there && disc_reader::take(Disc::kFile, 0x20, got.data()) && got[5] == 5, "the game does not wait for a slow drive beyond its next picture, and gets the data later");

    hangs.slow = 1500;
    disc_reader::g_longest = std::chrono::milliseconds(20);
    disc_reader::ask(Disc::kFile, 0x20);
    const bool stuck = !disc_reader::take(Disc::kFile, 0x20, got.data());
    disc_reader::g_longest = std::chrono::milliseconds(700);
    const bool renewed = hangs.renew(std::make_unique<Disc>(0x200, 1));
    disc_reader::again();
    check(stuck && renewed && disc_reader::take(Disc::kFile, 0x20, got.data()) && got[5] == 6, "the disc opened anew is read while the read before still hangs");
    disc_reader::g_longest = longest;
    ios_start(nullptr, 0x52385050);
}

// Who closes the menu doesn't wait for the disc that its figures are read from.
static void figures_of_a_slow_disc() {
    const auto disc = std::make_shared<Disc>(0x200, 0, "wicon.tpl");
    disc->slow = 600;
    auto studio = art::Studio::open(disc, "", art::Studio::For::Menu);
    while (disc->slow) std::this_thread::yield();
    const auto before = std::chrono::steady_clock::now();
    studio = nullptr;
    check(std::chrono::steady_clock::now() - before < std::chrono::milliseconds(300), "the menu's figures are let go of while the disc is read");
    while (disc.use_count() > 1) std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

// A changed copy of the game is only played when everything that we write over is where a known version has it.
static void changed_programs() {
    const auto maps = console::all_maps();
    bool whole = !maps.empty(), noticed = true, all_changes = true, all_natives = true;
    for (const console::Map& map : maps) {
        recomp::Program program;
        program.add({0x80004000, true, Bytes(0x400000)});
        program.add({guestmap::kModuleBase, true, Bytes(0x100000)});
        const auto word = [&](uint32_t at) -> uint32_t& {
            for (auto& area : program.areas) if (at >= area.lo && at < area.hi) return area.words[(at - area.lo) >> 2];
            fatal("%08X is not in the program", at);
            exit(1);
        };
        std::set<uint32_t> places;
        for (const console::Place& p : console::places(map)) word(p.address) = p.code, places.insert(p.address);
        whole &= console::fits(program, map);
        for (const console::Place& p : console::places(map)) {
            const uint32_t was = std::exchange(word(p.address), ~p.code);
            noticed &= !console::fits(program, map);
            word(p.address) = was;
        }
        for (const auto& w : console::changes(map, true).writes) all_changes &= places.contains(w.addr);
        for (const auto& [name, at] : map)
            if (name != "KPADCalibrateDPD") for (const auto& n : console::find_natives({{name, at}})) all_natives &= places.contains(n.address);
    }
    check(whole && noticed, "a program that differs where ours is written over it is no known one");
    check(all_changes, "every place that we change is compared");
    check(all_natives, "and the start of every function that ours take the place of (natives.cpp, kStarts)");
}

// ---- code of a guest, interpreted

std::vector<uint32_t> g_log;
std::binary_semaphore g_end{0};
static void log_native(Cpu* c) { g_log.push_back(c->r[3]); }
static void end_native(Cpu*) {
    g_end.release();
    for (;;) std::this_thread::sleep_for(std::chrono::hours(1));
}
static uint32_t branch(uint32_t from, uint32_t to) { return 0x48000001 | ((to - from) & 0x3FFFFFC); }

static void interrupts() {
    using namespace console;
    Cpu c = new_console(4000);
    recomp::g_interpret_all = true;
    recomp::set_natives({{kCode + 0x800, log_native}});
    // the handler writes its stack pointer down and takes the report of the retrace back
    put_code(machine.addresses.interrupt_handler, {0x3C80CC00, 0x38A00000, 0xB0A42030, 0x7C230B78, 0x7C0802A6, 0x7C0903A6, branch(kCode + 0x118, kCode + 0x800), 0x7C0902A6, 0x7C0803A6, 0x4E800020});
    // interrupts off, a long loop, a mark, interrupts on, a mark
    put_code(kCode, {0x7CA802A6, 0x60000000, 0x3C000010, 0x7C0903A6, 0x42000000, 0x38600001, branch(kCode + 0x18, kCode + 0x800), 0x38008000, 0x5400043E, 0x7C000124,
                     0x38600002, branch(kCode + 0x2C, kCode + 0x800), 0x7CA803A6, 0x4E800020});
    register_write(&c, 0xCC002030, 0x10010001, 4);
    register_write(&c, 0xCC003004, 0x100, 4);
    g_log.clear();
    recomp::interpret(&c, kCode);
    check(g_log == std::vector<uint32_t>{1, kHandlerStackTop - 16, 2} && c.r[1] == 0x80180000 && !machine.interrupts.in_handler,
          "an interrupt waits until it is let through, and its handler has a stack of its own");
}

// Three threads of the game's form that give way to each other; the second one ends.
static void threads() {
    using namespace console;
    new_console();
    constexpr uint32_t kThreads = 0x80120000, kLog = kCode + 0x800, kSelect = kCode + 0x810, kStop = kCode + 0x820, kLoop = kCode + 0x400, kExit = kCode + 0x500, kSwitch = kCode + 0x600;
    recomp::set_natives({{kLog, log_native}, {kSelect, select_thread}, {kStop, end_native}});
    const Addresses& at = machine.addresses;
    st32(at.switch_callback, kSwitch);
    put_code(kSwitch, {0x4E800020});
    // for i = 0 to 2: log(r31 + i); SelectThread(1)      ends by a return
    put_code(kLoop, {0x7FC802A6, 0x3BA00000, 0x7C7FEA14, branch(kLoop + 0xC, kLog), 0x38600001, branch(kLoop + 0x14, kSelect), 0x3BBD0001, 0x2C1D0003, 0x4082FFE8, 0x7FC803A6, 0x4E800020});
    // state of the current thread: ended; SelectThread(0)
    put_code(kExit, {0x3C808000, 0x808400E4, 0x38000000, 0xB00402C8, 0x38600000, branch(kExit + 0x14, kSelect)});
    const auto make = [&](uint32_t i, uint32_t priority) {
        const uint32_t t = kThreads + i * 0x400, queue = at.ready_queues + 8 * priority, last = ld32(queue + 4);
        st32(t + 4, 0x80130000 + 0x1000 * i), st32(t + 4 * 31, 0x10 * i), st32(t + 0x84, kExit), st32(t + 0x198, kLoop), st32(t + 0x2D0, priority);
        st16(t + 0x2C8, 1), st32(t + 0x2DC, queue), st32(t + 0x2E4, last);
        st32(last ? last + 0x2E0 : queue, t), st32(queue + 4, t);
        st32(at.ready_priorities, ld32(at.ready_priorities) | 0x80000000 >> priority);
        return t;
    };
    make(1, 16), make(2, 16), make(3, 20);
    st32(kThreads + 0x2D0, 16), st16(kThreads + 0x2C8, 2);
    st32(kCurrentThread, kThreads), st32(kCurrentContext, kThreads);
    // the first thread: the same loop, then the end, once the others have had their turns
    put_code(kCode, {0x3BE00000, branch(kCode + 4, kLoop), 0x3BE00050, branch(kCode + 0xC, kLoop), branch(kCode + 0x10, kStop)});
    g_log.clear();
    start_first_thread(kCode, [](Cpu* c) { c->r[1] = 0x80180000; });
    g_end.acquire();
    check(g_log == std::vector<uint32_t>{0, 0x10, 0x20, 1, 0x11, 0x21, 2, 0x12, 0x22, 0x50, 0x51, 0x52}, "threads of the same priority take turns, less urgent ones wait");
}

// What runs aside leaves nothing, wherever it writes, and whether it ends or not.
static void aside_tests() {
    using namespace console;
    constexpr uint32_t kThread = kData + 0x8000;
    Cpu c = new_console(4000);
    gx::Pipe& pipe = hardware::pipe();
    pipe.set_linked(true);
    st32(kData + 0x1000, 11), st32(kData + 0x5000, 12), st32(0x90001000, 13);
    Bytes memory;
    const auto all = [] {
        Bytes b;
        for (const auto& [at, size] : kStateMemory) b.insert(b.end(), ppc_ptr(at), ppc_ptr(at) + size);
        return b;
    };
    const auto nothing_stays = [&](const char* what, bool ends, void (*run)(Cpu*)) {
        const Machine before = machine;
        const int32_t budget = c.budget;
        const gx::Pipe::State sent = pipe.state();
        const bool ended = aside::run(&c, c, kThread, run);
        check(ended == ends && all() == memory && !memcmp(&before, &machine, sizeof before) && c.budget == budget && pipe.state().position == sent.position && pipe.state().held == sent.held && !memcmp(pipe.state().line, sent.line, sent.held), std::string("nothing stays of what runs aside: ") + what);
    };
    memory = all();
    for (int i = 0; i < 3; i++)
        nothing_stays("it writes", true, [](Cpu* c) {
            st32(kData + 0x1000, 1), st32((kData + 0x1000) | guestmap::kUncached, 2), st32((kData + 0x5000) | guestmap::kUncached, 3), st32(kData + 0x5004, 4);
            memset(ppc_ptr(0x90001000), 7, 100000);
            std::thread([] { st32(0x91000000, 5); }).join();
            machine.video.fields += 9, c->budget -= 1000, c->r[1] -= 64, st32(c->r[1], 6);
        });
    const uint8_t begun[5] = {0x61, 1, 2, 3, 4};
    pipe.write(begun, sizeof begun);
    nothing_stays("it draws", true, [](Cpu* c) { ppc_hw_write(c, 0xCC008000, 0x61000001, 4); });
    // the game writes everywhere between two times, also where it has not for long
    bool good = true;
    for (uint32_t i = 0; i < 200; i++) {
        const uint32_t at = 0x90200000 + (i * 7919 % 300) * 0x5004;
        st32(at, i), c.r[5] = at + i % 5 * 0x8000;
        memory = all();
        good &= aside::run(&c, c, kThread, [](Cpu* c) { st32(c->r[5], 0xFFFFFFFF), st32(c->r[5] + 0x12340, 1); }) && all() == memory;
    }
    check(good, "nor while the game writes in between");
    aside::no_more();
    nothing_stays("it gives a device an order", false, [](Cpu* c) { st32(kData, 9), ppc_hw_write(c, 0xCD006800, 1, 4); });
    nothing_stays("it waits for a time that does not come", false, [](Cpu* c) { for (;;) c->budget -= 100000, ppc_clock(c); });
    nothing_stays("it waits for another thread", false, [](Cpu* c) { st16(kThread + 0x2C8, 4), c->r[3] = 0, select_thread(c); });
    pipe.set_position(0), pipe.set_linked(false);
}

void places_in_all_versions() {
    for (const console::Map& map : console::all_maps())
        for (const console::Arithmetic& a : console::arithmetic())
            if (std::string(a.name) != "HandleReverb")  // the Korean version has another one
                check(map.contains(a.name), std::string("each version's map has ") + a.name);
}

// the game's own functions that ours take the place of: comparing texts, and the shapes of a room by name
void searches() {
    Cpu c{};
    const auto run = [&](uint32_t address, uint32_t a, uint32_t b) {
        for (const auto& n : console::find_natives({{"strcmp", 1}, {"hitNameToPtr", 2}, {"mapWork", kData}}))
            if (n.address == address) c.r[3] = a, c.r[4] = b, n.run(&c);
        return c.r[3];
    };
    const auto text = [](uint32_t at, const char* t) { std::strcpy((char*)ppc_ptr(at), t); return at; };
    const uint32_t a = text(kData + 0x100, "wall_1"), b = text(kData + 0x111, "wall_1"), longer = text(kData + 0x120, "wall_10"), high = text(kData + 0x130, "\xE9"), none = text(kData + 0x140, "");
    check(!run(1, a, b) && (int32_t)run(1, a, longer) < 0 && (int32_t)run(1, longer, a) > 0 && (int32_t)run(1, high, a) > 0 && !run(1, none, none) && (int32_t)run(1, none, a) < 0,
          "texts compare as the game's do");

    // the second group in use, with two rooms: shapes "wall_10" and "wall_1" (gone); then "wall_1" and another "wall_1"
    const uint32_t work = kData + 0x1000, group = work + 0x34C, shapes = kData + 0x3000, parts = kData + 0x4000;
    st32(kData, work), st32(work + 0x698, 1), st32(group, 2);
    const uint32_t names[] = {longer, a, a, a};
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t shape = shapes + i * 0x114, part = parts + i * 4;
        st32(shape, i == 1 ? 0x00800000 : 0), st32(shape + 8, part), st32(part, names[i]);
    }
    for (uint32_t i = 0; i < 2; i++) st32(group + i * 0x1A4 + 0x188, 2), st32(group + i * 0x1A4 + 0x18C, shapes + 2 * i * 0x114);
    check(run(2, b, 0) == shapes + 2 * 0x114 && run(2, longer, 0) == shapes && !run(2, high, 0) && !run(2, 0, 0), "the first shape with a name that is not gone");
    st32(group, 0);
    check(!run(2, b, 0), "no rooms, no shape");

    // Another thread's turn or a save state is wanted: only a loaded state goes on in the game's own memcpy.
    static int fetched, own_runs;
    fetched = own_runs = 0;
    const auto dropped = std::exchange(console::g_cache_dropped, [](uint32_t, uint32_t) { fetched++; });
    for (const auto& n : console::find_natives({{"memcpy", 3}})) {
        const PpcFunc own = std::exchange(*n.own, [](Cpu*) { own_runs++; });
        for (const uint32_t why : {0u, 1u, 2u}) {
            st32(kData + 0x200, 0);
            c.preempt = why, c.r[3] = kData + 0x200, c.r[4] = a, c.r[5] = 4;
            n.run(&c);
            check(ld32(kData + 0x200) == ld32(a), "memcpy copies");
        }
        *n.own = own;
    }
    console::g_cache_dropped = dropped;
    check(fetched == 3 && !own_runs, "memcpy fetches what the graphics chip has made, also while another thread is waiting for its turn");
}

void own_words() {
    const auto changed = [](std::string text) { return console::own_words::change_text(text.data(), text.size()), text; };
    const std::string before("sousa_01\0Menu\0sousa_02\0", 23), after("\0sousa_03\0Flip\0", 15);
    check(changed(before + "Controls" + after) == before + "Settings" + after, "the word beside \"+\" is the app's");
    check(changed(before + "Controles" + after) == before + "Ajustes  " + after, "a shorter word keeps the length");
    check(changed(before + "Other" + after) == before + "Other" + after, "an unknown word stays");
    check(changed(before) == before, "a text that ends early stays");
    const std::string names("\0sousa_02\0\0\0\0sousa_03\0", 22);
    check(changed(names + before + "Controls" + after) == names + before + "Settings" + after, "in all memory the program's name comes first");
    check(changed("Press <icon PAD_MINUS 0.67 28 0 2> and") == "Press <icon PAD_PLUS 0.670 28 0 2> and", "the sign in 1-3 asks for the button that is there");

    const auto put = [](Bytes& b, size_t i, size_t v) { b[2 * i] = uint8_t(v >> 8), b[2 * i + 1] = uint8_t(v); };
    constexpr size_t kPictures = 40;
    Bytes file(2 * (kPictures + 1) + 12 * kPictures);
    put(file, 0, kPictures);
    for (size_t i = 0; i < kPictures; i++) put(file, i + 1, 2 * (kPictures + 1) + 12 * i);
    Bytes other = file;
    put(other, 14, 2 * (kPictures + 1) + 12 * 14), put(other, 15, 2 * (kPictures + 1) + 12 * 13);
    Bytes older = other;
    put(other, 38, 2 * (kPictures + 1) + 12 * 38), put(other, 39, 2 * (kPictures + 1) + 12 * 37);
    check(console::own_words::change_pictures(file.data(), file.size()) && file == other, "\"+\" and \"-\" change places");
    check(!console::own_words::change_pictures(file.data(), file.size()) && file == other, "and only once");
    check(console::own_words::change_pictures(older.data(), older.size()) && older == other, "in a save state of an older version the strips at the edges follow");
    Bytes none(file.size());
    check(!console::own_words::change_pictures(none.data(), none.size()), "another file stays");
}

int main(int argc, char** argv) {
    if (argc != 2) return fprintf(stderr, "usage: system_test NEW_FOLDER\n"), 2;
    if (!mem::init()) return printf("no room for the console's memory\n"), 1;
    settings_files();
    own_words();
    places_in_all_versions();
    searches();
    start_state(argv[1]);
    gx::Pipe pipe([](const uint8_t*, size_t) {}, ppc_ptr(guestmap::kTextBase));
    hardware::connect(&pipe);
    clock_and_registers();
    requests();
    lost_disc();
    figures_of_a_slow_disc();
    changed_programs();
    input_tests();
    sound_tests();
    save_tests(std::string(argv[1]) + "/saves");
    untrusted_tests(argv[1]);
    crash_redact_tests();
    mods_tests();
    hud_map_tests();
    hud_page_tests();
    hud_rooms_tests();
    hud_chapter_tests();
    hud_level_map_tests();
    hud_tests();
    interrupts();
    threads();
    aside_tests();
    printf("%s\n", g_failed ? "FAILED" : "all ok");
    fflush(stdout);
    _Exit(g_failed != 0);  // threads of the test are left
}
