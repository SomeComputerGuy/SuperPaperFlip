// Backups, restores, interrupted ones, and saves from a Wii or Dolphin: backup_test NEW_FOLDER
#include <cstddef>
#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#ifdef __linux__
#include <sys/syscall.h>
#endif

#include "backup.h"
#include "recomp_table.h"
#include "runtime.h"
#include "states.h"
#include "system/saves.h"
#include "system/wii_save.h"

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
using namespace console;

const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;
void log_msg(const char* format, ...) { (void)format; }

namespace states {
bool working() { return false; }
std::string why_not(const std::string& file) {
    std::ifstream f(file);
    std::string word;
    f >> word;
    return word == "old" ? "backup_states_other_app" : "";
}
}  // namespace states

#ifdef __linux__
static std::set<std::string> g_flushed;  // by their names at that time
extern "C" int fsync(int file) {
    std::error_code e;
    g_flushed.insert(fs::read_symlink("/proc/self/fd/" + std::to_string(file), e).string());
    return (int)syscall(SYS_fsync, file);
}
#endif

static int g_failed = 0;
static fs::path g_at;

static void check(bool ok, const std::string& what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    g_failed += !ok;
}

static Bytes read(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static void put(const fs::path& path, const Bytes& contents) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write((const char*)contents.data(), (std::streamsize)contents.size());
}

static Bytes words(const char* s) { return {s, s + strlen(s)}; }

static Bytes game(int level) {
    Bytes s(save_file::kSize);
    s[0x1B17] = (uint8_t)level;
    uint32_t sum = 4 * 0xFF;
    for (size_t i = 0; i < 0x25B0; i++) sum += s[i];
    for (int i = 0; i < 4; i++) s[0x25B0 + i] = (uint8_t)(sum >> (24 - 8 * i)), s[0x25B4 + i] = (uint8_t)~s[0x25B0 + i];
    return s;
}

static fs::path file(int n) { return g_at / "save/R8PE" / ("wiimario0" + std::to_string(n)); }

static std::vector<int> levels() {
    std::vector<int> all;
    for (int n = 0; n < 4; n++) all.push_back(save_file::look(read(file(n))).state == save_file::State::Damaged ? -1 : save_file::look(read(file(n))).level);
    return all;
}
using Levels = std::vector<int>;

static void start_with(const Levels& all) {
    fs::remove_all(g_at);
    for (int n = 0; n < 4; n++) put(file(n), all[n] ? game(all[n]) : save_file::unused());
    put(g_at / "save/R8PE/banner.bin", words("banner"));
}

static backup::Found read_files(const std::vector<fs::path>& paths) {
    std::vector<backup::File> files;
    for (const fs::path& p : paths) files.push_back({p.filename().string(), open(p.string().c_str(), O_RDONLY)});
    const backup::Found found = backup::read(files);
    for (const backup::File& f : files) close(f.fd);
    return found;
}

static std::string write(const fs::path& to, const backup::Parts& parts) {
    const int f = open(to.string().c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    const std::string error = backup::write(f, parts, (g_at / "settings").string());
    close(f);
    return error;
}

static bool restore(const backup::Parts& parts) {
    std::vector<std::string> refused;
    return backup::settle(backup::restore(parts, refused).empty()).empty();
}

static bool finish() { return backup::finish().empty(); }

static size_t sets() {
    size_t n = 0;
    for (const auto& k : backup::kept()) n += k.whole;
    return n;
}

static void whole_backup() {
    start_with({5, 0, 7, 0});
    put(g_at / "states/slot1.state", words("one")), put(g_at / "states/slot1.png", words("picture")), put(g_at / "states/slot2.state", words("old")), put(g_at / "states/auto1.state", words("auto"));
    put(g_at / "settings", words("volume=50"));
    const fs::path zip = g_at / "all.zip";
    check(backup::there().save && backup::there().states && write(zip, {true, true, true}).empty(), "a backup is written");
    put(file(0), game(6)), put(file(3), game(1));
    put(g_at / "states/slot1.state", words("changed")), put(g_at / "states/slot2.state", words("changed"));
    const backup::Found found = read_files({zip});
    check(found.error.empty() && found.parts.save && found.parts.states && found.parts.settings && found.slots == std::vector<int>{1, 2} && found.damaged.empty(), "all of it is found again");
    check(levels() == Levels{6, 0, 7, 1} && read(backup::settings_file()) == words("volume=50"), "reading it changes nothing");
    std::vector<std::string> refused;
    check(backup::restore({true, true, false}, refused).empty() && refused == std::vector<std::string>{"backup_states_other_app"}, "a save state of another version stays out");
    check(read(g_at / "states/slot1.state") == words("changed") && backup::settle(true).empty() && std::distance(fs::directory_iterator(g_at / "states"), {}) == 4, "nothing changes before all of it is there");
    check(read(g_at / "states/slot1.state") == words("one") && read(g_at / "states/slot2.state") == words("changed"), "the others are there at once");
    check(levels() == Levels{6, 0, 7, 1}, "the save files wait for the next start");
    put(file(0), game(8));  // the game saves once more before it ends
    backup::forget();
    check(finish() && levels() == Levels{5, 0, 7, 0} && read(g_at / "save/R8PE/banner.bin") == words("banner"), "then they are in place");
    const auto kept = backup::kept();
    check(kept.size() == 1 && kept[0].whole && kept[0].files.size() == 3 && kept[0].files[0].look.level == 8, "and those from before are kept, with the last save of the game");
    check(finish() && levels() == Levels{5, 0, 7, 0}, "once only");
    const auto back = backup::read_kept(kept[0].id);
    check(back.error.empty() && restore({true, false, false}) && finish() && levels() == Levels{8, 0, 7, 1} && sets() == 2, "they can be brought back");
    backup::read_kept(kept[0].id), restore({true, false, false}), finish();
    check(levels() == Levels{8, 0, 7, 1} && sets() == 2, "the same save is not kept twice");
}

static void single_files() {
    start_with({5, 6, 0, 0});
    put(g_at / "in/wiimario01", game(9));
    check(read_files({g_at / "in/wiimario01"}).error.empty() && restore({true, false, false}) && finish() && levels() == Levels{5, 9, 0, 0}, "one file changes only that one");
    put(g_at / "in/wiimario00", Bytes(save_file::kSize)), put(g_at / "in/wiimario02", game(3));
    backup::Found found = read_files({g_at / "in/wiimario00", g_at / "in/wiimario02"});
    check(found.damaged == std::vector<int>{1} && restore({true, false, false}) && finish() && levels() == Levels{5, 9, 3, 0}, "a damaged one stays out");
    check(read_files({g_at / "in/wiimario00"}).error == "backup_damaged" && read_files({}).error == "backup_nothing_files", "without a good one there is nothing to restore");
    Bytes foreign = game(3);
    foreign[0x1B70] = 0x70;
    put(g_at / "in/wiimario00", foreign);
    check(!read_files({g_at / "in/wiimario00"}).error.empty(), "neither with an item that the game does not know");
    fs::remove_all(g_at / "save/R8PE");
    check(read_files({g_at / "in/wiimario02"}).error.empty() && restore({true, false, false}) && finish() && levels() == Levels{0, 0, 3, 0}, "without a save before, the missing files are empty ones");

    start_with({5, 0, 0, 0});
    for (int level = 6; level < 9; level++) saves::write((g_at / "save/R8PE").string(), "wiimario00", game(level));
    const auto kept = backup::kept();
    check(kept.size() == 3 && !kept[0].whole && kept[0].files[0].file == 1, "the files from before each saving are listed");
    std::string id;
    for (const auto& k : kept) if (k.files[0].look.level == 6) id = k.id;
    check(backup::read_kept(id).error.empty() && restore({true, false, false}) && finish() && levels() == Levels{6, 0, 0, 0}, "and one can be brought back");
    check(fs::exists(g_at / "save/R8PE/backups") && sets() == 1, "the earlier copies stay with the save in use");
}

static void damaged_zips() {
    start_with({5, 6, 7, 8});
    const fs::path zip = g_at / "all.zip";
    write(zip, {true, false, false});
    const Bytes good = read(zip);
    bool refused = true, same = true;
    for (size_t n = 0; n < good.size(); n += good.size() / 60 + 1) {
        put(zip, Bytes(good.begin(), good.begin() + (ptrdiff_t)n));
        refused &= !read_files({zip}).error.empty();
        same &= levels() == Levels{5, 6, 7, 8};
    }
    check(refused && same, "a zip file that was cut short is refused, wherever");
    Bytes other = good;
    other[60] ^= 0xFF;
    put(zip, other);
    const auto found = read_files({zip});
    check(!found.error.empty() && levels() == Levels{5, 6, 7, 8}, "so is one with a wrong byte");
}

// the state of the folders after each step of finish(), as an end of the program there leaves it
static void interrupted() {
    const auto prepare = [] {
        start_with({5, 6, 7, 8});
        saves::write((g_at / "save/R8PE").string(), "wiimario00", game(9));
        put(g_at / "in/wiimario00", game(20)), put(g_at / "in/wiimario01", game(21));
        read_files({g_at / "in/wiimario00", g_at / "in/wiimario01"});
    };
    const fs::path now = g_at / "save/R8PE", waits = g_at / "save/restored/R8PE";
    const Levels before = {9, 6, 7, 8}, after = {20, 21, 7, 8};
    prepare();
    check(finish() && levels() == before && !fs::exists(g_at / "save/restoring"), "ended while a backup is read: nothing has changed");
    prepare(), restore({true, false, false});
    put(waits / "wiimario02.new", words("half"));
    check(finish() && levels() == after, "ended while the files are completed");
    prepare(), restore({true, false, false});
    for (int n : {2, 3}) fs::copy_file(file(n), waits / file(n).filename());
    fs::rename(now / "backups", waits / "backups");
    check(finish() && levels() == after && fs::exists(now / "backups") && sets() == 1, "ended after the earlier copies have moved");
    prepare(), restore({true, false, false});
    for (int n : {2, 3}) fs::copy_file(file(n), waits / file(n).filename());
    fs::rename(now / "backups", waits / "backups");
    fs::create_directories(g_at / "save/before-20261231-101112");
    fs::rename(now, g_at / "save/before-20261231-101112/R8PE");
    check(finish() && levels() == after && sets() == 1, "ended between the two changes of names");
#ifndef _WIN32
    if (geteuid() != 0) {
        prepare(), restore({true, false, false});
        fs::permissions(waits, fs::perms::owner_read | fs::perms::owner_exec);  // the device does not take the rest of the files
        check(!finish() && levels() == before, "when it cannot be put in place, the save from before stays");
        if (fs::exists(waits)) fs::permissions(waits, fs::perms::owner_all);
    }
#endif
}

// a backup that lacks what the player chose is none
static void unreadable() {
    const auto start = [] {
        start_with({5, 0, 0, 0});
        put(g_at / "states/slot1.state", words("one")), put(g_at / "settings", words("volume=50"));
    };
    const fs::path zip = g_at / "all.zip";
    start();
    fs::rename(g_at / "save", g_at / "pulled out");
    check(write(zip, {true, false, true}) == "backup_unreadable" && backup::there().save, "no backup without the save files");
    start();
    for (int n = 0; n < 4; n++) put(file(n), {});
    check(write(zip, {true, false, false}) == "backup_unreadable", "nor with empty ones only");
    start();
    fs::remove_all(g_at / "states");
    check(write(zip, {true, true, false}) == "backup_unreadable" && write(zip, {true, false, false}).empty(), "nor without the save states");
    check(backup::read_kept("before-20260101-000000").error == "restore_unreadable", "an earlier save that is gone cannot be brought back");
#ifndef _WIN32
    if (geteuid() == 0) return;
    start();
    fs::permissions(g_at / "save/R8PE", fs::perms::none);
    check(write(zip, {true, false, true}) == "backup_unreadable" && backup::there().save, "nor from a folder that cannot be read");
    fs::permissions(g_at / "save/R8PE", fs::perms::owner_all);
    put(g_at / "save/R8PP/wiimario00", game(3));
    fs::permissions(g_at / "save/R8PP", fs::perms::none);
    check(write(zip, {true, false, false}) == "backup_unreadable", "also when it is one of two");
    fs::permissions(g_at / "save/R8PP", fs::perms::owner_all);
#endif
}

// a power cut after a restore, whose files the device did not have yet
static void not_whole() {
    const fs::path waits = g_at / "save/restored/R8PE", zip = g_at / "all.zip";
    const auto prepare = [&] {
        start_with({5, 6, 7, 8});
        write(zip, {true, false, false});
        put(file(0), game(9));
        read_files({zip}), restore({true, false, false});
    };
    const auto refused = [&](const std::string& what) {
        check(backup::finish() == "backup_not_whole" && levels() == Levels{9, 6, 7, 8} && sets() == 0 && !fs::exists(waits.parent_path()) && finish(), what);
    };
#ifdef __linux__
    g_flushed.clear(), prepare();
    bool all = true;
    for (const char* name : {"R8PE/wiimario00", "R8PE/wiimario01", "R8PE/wiimario02", "R8PE/wiimario03", "R8PE/banner.bin", "R8PE"}) all &= g_flushed.contains(fs::weakly_canonical(g_at / "save/restoring/save" / name).string());
    check(all, "the device has the restored files before they take their place");
#endif
    prepare(), put(waits / "wiimario00", {});
    refused("a restored file that is empty is not used");
    prepare(), put(waits / "wiimario02", Bytes(save_file::kSize));
    refused("nor one of zeros");
    prepare(), fs::remove(waits / "wiimario03");
    refused("nor a save that lacks a file");
    prepare(), put(waits / "banner.bin", words("ban"));
    refused("nor one with a short banner");
    prepare(), put(waits.parent_path() / "files", {});
    refused("nor one whose list is gone");
    prepare(), put(file(3), {});  // a damaged one in use goes on with the others when the backup has none for it
    put(g_at / "in/wiimario00", game(20));
    read_files({g_at / "in/wiimario00"});
    check(restore({true, false, false}) && finish() && levels() == Levels{20, 6, 7, -1}, "a file that the backup does not have stays as it is, also a damaged one");
}

static void all_or_nothing() {
    const fs::path zip = g_at / "all.zip";
    start_with({5, 0, 0, 0});
    put(g_at / "states/slot1.state", words("one")), put(g_at / "states/slot1.png", words("picture")), put(g_at / "settings", words("volume=50"));
    write(zip, {true, true, true});
    put(file(0), game(9)), put(g_at / "states/slot1.state", words("later"));
    read_files({zip});
    std::vector<std::string> refused;
    check(backup::restore({true, true, true}, refused).empty() && backup::settle(false) == "files_not_written", "the settings cannot be written");
    check(read(g_at / "states/slot1.state") == words("later") && std::distance(fs::directory_iterator(g_at / "states"), {}) == 2, "then the save states stay");
    put(file(0), game(10));
    check(finish() && levels() == Levels{10, 0, 0, 0} && sets() == 0, "and the save does not change at the next start");
}

static void names() {
    start_with({5, 0, 0, 0});
    put(g_at / "save/before-chapter5/R8PE/wiimario00", game(4)), put(g_at / "save/before-20261231-101112-2/R8PE/wiimario00", game(3));
    check(backup::kept().size() == 1 && backup::kept()[0].id == "before-20261231-101112-2", "a copy that the player made is not one of the earlier saves");
    put(g_at / "mine.zip", words("older")), put(g_at / "mine", words("other"));
    const auto target = [](const char* name) { return backup::target((g_at / name).string()); };
    check(target("mine").asks && target("mine").file == (g_at / "mine.zip").string(), "a backup is not written over another without a question");
    check(!target("new").asks && target("new").file == (g_at / "new.zip").string() && !target("mine.zip").asks && target("other.ZIP").file == (g_at / "other.ZIP").string(), "which the system's window has asked for the whole name");
}

static void from_consoles() {
    // AES-128 CBC: NIST SP 800-38A, F.2.2, first two blocks
    const auto hex = [](const char* s) {
        Bytes all;
        for (; *s; s += 2) all.push_back((uint8_t)strtol(std::string(s, 2).c_str(), nullptr, 16));
        return all;
    };
    wii_save::Key key, iv;
    const Bytes test_key = words("2b7e151628aed2a6 abf7158809cf4f3c\n"), test_iv = hex("000102030405060708090a0b0c0d0e0f");
    memcpy(iv.data(), test_iv.data(), 16);
    Bytes data = hex("7649abac8119b246cee98e9b12e9197d5086cb9b507219ee95db113a917678b2");
    check(wii_save::read_key(test_key, key), "a key in letters is read");
    wii_save::decrypt(key, iv, data.data(), data.size());
    check(data == hex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"), "AES as in its standard");

    // the same two blocks as a file in a data.bin
    Bytes bin(0xF0C0 + 0x80 + 0x80 + 0x40);
    const auto number = [&](size_t at, uint32_t v) { for (int i = 0; i < 4; i++) bin[at + i] = (uint8_t)(v >> (24 - 8 * i)); };
    number(0xF0C0, 0x70), number(0xF0C4, 0x426B0001), number(0xF0CC, 1);
    memcpy(&bin[0xF0C0 + 0x64], "R8PP", 4);
    number(0xF140, 0x03ADF17E), number(0xF144, 32), bin[0xF14A] = 1;
    memcpy(&bin[0xF14B], "wiimario00", 10), memcpy(&bin[0xF140 + 0x50], iv.data(), 16);
    const Bytes stored = hex("7649abac8119b246cee98e9b12e9197d5086cb9b507219ee95db113a917678b2");
    memcpy(&bin[0xF1C0], stored.data(), 32);
    wii_save::Save save;
    check(wii_save::game_of(bin) == "R8PP" && wii_save::open(bin, key, save) && save.files.size() == 1 && save.files["wiimario00"] == data, "a file of a Wii is taken apart");
    bool safe = true;
    for (size_t n = 0; n < bin.size(); n += 97) safe &= !wii_save::open(Bytes(bin.begin(), bin.begin() + (ptrdiff_t)n), key, save);
    check(safe, "one that was cut short is refused");
    start_with({5, 0, 0, 0});
    put(g_at / "in/data.bin", bin), put(g_at / "in/sd-key.txt", test_key);
    check(read_files({g_at / "in/data.bin"}).error == "backup_wii_key", "without the key the player is told so");
    check(read_files({g_at / "in/data.bin", g_at / "in/sd-key.txt"}).error == "backup_wii_wrong_key", "and when it gives no save");

    const fs::path nand = g_at / "dolphin/Wii/title/00010000";
    put(nand / "52385050/data/wiimario00", game(30)), put(nand / "52385045/data/wiimario00", game(31)), put(nand / "52385045/data/wiimario02", game(32));
    put(nand / "524D4745/data/other", words("another game"));
    const auto found = backup::read_folder((g_at / "dolphin").string());
    check(found.error.empty() && found.other.empty() && restore({true, false, false}) && finish() && levels() == Levels{31, 0, 32, 0}, "a folder of Dolphin: the save of this game");
    fs::remove_all(nand / "52385045");
    const auto other = backup::read_folder((g_at / "dolphin").string());
    check(other.error.empty() && other.other == "R8PP" && restore({true, false, false}) && finish() && levels()[0] == 30, "or that of another version of it");
    check(backup::read_folder((g_at / "in").string()).error == "backup_wii_wrong_key" && backup::read_folder((g_at / "states").string()).error == "backup_nothing_folder", "a folder of an SD card, and one without a save");
}

int main(int argc, char** argv) {
    if (argc < 2) return printf("backup_test NEW_FOLDER\n"), 2;
    g_at = fs::path(argv[1]) / "app";
    backup::use((g_at / "save").string(), (g_at / "states").string(), "settings.test");
    backup::play("R8PE");
    whole_backup();
    single_files();
    damaged_zips();
    interrupted();
    unreadable();
    not_whole();
    all_or_nothing();
    names();
    from_consoles();
    fs::remove_all(argv[1]);
    printf("%s\n", g_failed ? "FAILED" : "all ok");
    return g_failed != 0;
}
