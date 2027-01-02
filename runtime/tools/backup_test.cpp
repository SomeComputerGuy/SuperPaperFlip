// Backups, restores, interrupted ones, and saves from a Wii or Dolphin: backup_test NEW_FOLDER
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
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
#include <thread>
#include <sys/stat.h>
#ifdef __linux__
#include <dlfcn.h>
#include <sys/syscall.h>
#include <sys/wait.h>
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
static std::atomic<bool> g_writes{false};
bool working() { return g_writes; }
std::string why_not(const std::string& file) {
    std::ifstream f(file);
    std::string word;
    f >> word;
    return word == "old" ? "backup_states_other_app" : "";
}
}  // namespace states

#ifdef __linux__
// All changes of names, all deleting and all flushing: after `g_steps` of them the program ends, or they do not work any more, or one of them.
enum class Then { Nothing, End, Fail, FailOnce };
static Then g_then = Then::Nothing;
static int g_steps = 0;
static bool stops() {
    if (g_then == Then::Nothing || g_steps-- > 0) return false;
    if (g_then == Then::End) _exit(7);
    if (g_then == Then::FailOnce) g_then = Then::Nothing;
    errno = EIO;
    return true;
}
template <typename F>
static F real(const char* name) { return (F)dlsym(RTLD_NEXT, name); }
extern "C" int rename(const char* from, const char* to) noexcept { return stops() ? -1 : real<int (*)(const char*, const char*)>("rename")(from, to); }
extern "C" int remove(const char* path) noexcept { return stops() ? -1 : real<int (*)(const char*)>("remove")(path); }
extern "C" int unlink(const char* path) noexcept { return stops() ? -1 : real<int (*)(const char*)>("unlink")(path); }
extern "C" int unlinkat(int at, const char* path, int flags) noexcept { return stops() ? -1 : real<int (*)(int, const char*, int)>("unlinkat")(at, path, flags); }
static std::set<std::string> g_flushed;  // by their names at that time
extern "C" int fsync(int file) {
    if (stops()) return -1;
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

static Bytes played(Bytes s, uint32_t steps) {
    uint32_t sum = 4 * 0xFF;
    for (int i = 0; i < 4; i++) s[0x1C + i] = (uint8_t)(steps >> (24 - 8 * i));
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

static std::string settings() { return (g_at / "settings").string(); }

static bool take_settings(const std::string& file) {
    std::error_code e;
    fs::copy_file(file, g_at / "settings.part", fs::copy_options::overwrite_existing, e);
    if (!e) fs::rename(g_at / "settings.part", settings(), e);
    return !e;
}

static std::string restored(const backup::Parts& parts) {
    std::vector<std::string> refused;
    const std::string error = backup::restore(parts, settings(), refused);
    return error.empty() ? backup::settle() : error;
}

static bool restore(const backup::Parts& parts) { return restored(parts).empty(); }

static std::set<std::string> names(const fs::path& folder) {
    std::set<std::string> all;
    std::error_code e;
    for (fs::directory_iterator it(folder, e), end; !e && it != end; it.increment(e)) all.insert(it->path().filename().string());
    return all;
}

static bool finish() { return backup::finish().empty(); }
static void before_all();
static std::string all_of_it();
static bool nothing_left();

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
    check(levels() == Levels{6, 0, 7, 1} && read(g_at / "save/restoring/settings") == words("volume=50"), "reading it changes nothing");
    std::vector<std::string> refused;
    check(backup::restore({true, true, false}, "", refused).empty() && refused == std::vector<std::string>{"backup_states_other_app"}, "a save state of another version stays out");
    check(read(g_at / "states/slot1.state") == words("changed") && backup::settle().empty(), "nothing changes before all of it is there");
    check(read(g_at / "states/slot1.state") == words("one") && read(g_at / "states/slot2.state") == words("changed"), "the others are there at once");
    check(levels() == Levels{6, 0, 7, 1}, "the save files wait for the next start");
    put(file(0), game(8));  // the game saves once more before it ends
    backup::forget();
    check(finish() && levels() == Levels{5, 0, 7, 0} && read(g_at / "save/R8PE/banner.bin") == words("banner"), "then they are in place");
    const auto kept = backup::kept();
    check(names(g_at / "states") == std::set<std::string>{"slot1.state", "slot1.png", "slot2.state", "auto1.state"}, "nothing of it is left among the save states");
    check(kept.size() == 1 && kept[0].whole && kept[0].files.size() == 3 && kept[0].files[0].look.level == 8, "and those from before are kept, with the last save of the game");
    check(finish() && levels() == Levels{5, 0, 7, 0}, "once only");
    const auto back = backup::read_kept(kept[0].id);
    check(back.error.empty() && restore({true, false, false}) && finish() && levels() == Levels{8, 0, 7, 1} && sets() == 2, "they can be brought back");
    backup::read_kept(kept[0].id), restore({true, false, false}), finish();
    check(levels() == Levels{8, 0, 7, 1} && sets() == 2, "the same save is not kept twice");
}

// The unpacked states are not copied once more, and a zip file from an app that only hands over its bytes is read, too.
static void whole_backup_once() {
#ifdef __linux__
    start_with({5, 0, 0, 0});
    put(g_at / "states/slot1.state", words("one"));
    const fs::path zip = g_at / "all.zip";
    write(zip, {true, true, false}), put(g_at / "states/slot1.state", words("changed"));
    struct stat unpacked{}, there{};
    bool copied = false;
    read_files({zip});
    std::error_code e;
    for (const auto& f : fs::recursive_directory_iterator(g_at / "save/restoring", e)) copied |= f.path().filename() == "backup.zip";
    stat((g_at / "save/restoring/states/slot1.state").string().c_str(), &unpacked);
    check(!copied && restore({true, true, false}) && stat((g_at / "states/slot1.state").string().c_str(), &there) == 0 && unpacked.st_ino && there.st_ino == unpacked.st_ino, "what a backup holds is written once");
    finish();
    int ends[2];
    check(pipe(ends) == 0, "a pipe");
    std::thread giver([&] {
        const Bytes all = read(zip);
        for (size_t at = 0; at < all.size();) {
            const auto n = ::write(ends[1], all.data() + at, all.size() - at);
            if (n <= 0) break;
            at += (size_t)n;
        }
        close(ends[1]);
    });
    const backup::Found found = backup::read({{"all.zip", ends[0]}});
    giver.join(), close(ends[0]);
    check(found.error.empty() && found.parts.save && found.slots == std::vector<int>{1}, "a zip file that comes through a pipe is found whole");
    backup::forget();
#endif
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
    check(save_file::look(played(game(6), 3600 * 75 + 3599)).minutes == 75, "a save says how long it was played");
    check(backup::free_file() == 2, "a new game has the first empty file");
    start_with({1, 2, 3, 4});
    check(backup::free_file() == 0, "or none");
    put(file(1), save_file::damaged());
    check(backup::free_file() == 0, "a damaged one is not empty");
    fs::remove(file(3));
    check(backup::free_file() == 4, "one that is not there is");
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
    const fs::path waits = g_at / "save/restored/save/R8PE";
    const Levels before = {9, 6, 7, 8}, after = {20, 21, 7, 8};
    prepare();
    check(finish() && levels() == before && !fs::exists(g_at / "save/restoring"), "ended while a backup is read: nothing has changed");
    prepare(), restore({true, false, false});
    put(waits / "wiimario02.new", words("half"));
    check(finish() && levels() == after, "ended while the files are completed");
#ifndef _WIN32
    if (geteuid() != 0) {
        prepare(), restore({true, false, false});
        fs::permissions(waits, fs::perms::owner_read | fs::perms::owner_exec);  // the device does not take the rest of the files
        check(!finish() && levels() == before, "when it cannot be put in place, the save from before stays");
        for (const char* in : {"save/restoring/save/R8PE", "save/restore-done/save/R8PE"})
            if (fs::exists(g_at / in)) fs::permissions(g_at / in, fs::perms::owner_all);
        check(finish() && levels() == before && nothing_left(), "and what was to be put there goes as soon as it can");

        // the list of a restore that is in use cannot be deleted, and the player goes on
        const fs::path ready = g_at / "save/restored", stuck = g_at / "save/restore-done/stuck";
        const auto lock = [&](bool on) {
            if (on) put(stuck / "file", {});
            for (const fs::path& p : {ready, stuck}) if (fs::exists(p)) fs::permissions(p, on ? fs::perms::owner_read | fs::perms::owner_exec : fs::perms::owner_all);
        };
        const auto play_on = [&](int file = 0) {
            prepare(), restore({true, false, false});
            lock(true);
            const bool in_use = finish() && levels() == after && fs::exists(ready / "files");
            lock(false);
            saves::write((g_at / "save/R8PE").string(), "wiimario0" + std::to_string(file), game(40));
            return in_use;
        };
        check(play_on() && finish() && levels() == Levels{40, 21, 7, 8} && !fs::exists(ready), "what is played after a restore stays when only its list was left");
        const bool again = play_on();
        put(g_at / "in/wiimario03", game(33));
        read_files({g_at / "in/wiimario03"});
        check(again && restore({true, false, false}) && levels() == Levels{40, 21, 7, 8} && finish() && levels() == Levels{40, 21, 7, 33}, "also when another restore follows");
        for (const int file : {0, 2}) {  // one that the restore brought, and another one
            const bool half = play_on(file);
            put(ready / "save/R8PP/wiimario00", words("damaged"));  // a second game that is not in its place yet
            Bytes list = read(ready / "files");
            const Bytes more = words("save R8PP/wiimario00 100 0 0\n");
            list.insert(list.begin() + (std::find(list.begin(), list.end(), '\n') - list.begin()) + 1, more.begin(), more.end());
            put(ready / "files", list);
            backup::finish();
            bool kept = false;
            for (const auto& k : backup::kept())
                for (const auto& f : k.files) kept |= f.look.level == 40;
            check(half && levels() == before && kept, "a restore that has to be taken back leaves a copy of what was played since");
        }

        before_all(), restore({true, true, true}), lock(true);
        const bool all = finish() && all_of_it() == "new" && fs::exists(ready / "files");
        lock(false), put(settings(), words("volume=3")), fs::remove(g_at / "states/slot3.state");
        backup::use((g_at / "save").string(), (g_at / "states").string(), "settings.test", [](const std::string&) { return false; });
        check(all && finish() && read(settings()) == words("volume=3") && levels() == Levels{20, 21, 22, 23} && nothing_left(), "and what is set since");
        backup::use((g_at / "save").string(), (g_at / "states").string(), "settings.test", take_settings);

        before_all(), restore({true, true, false});  // the save waits for the next start, and that finds it damaged
        put(g_at / "states/slot1.state", words("a newer one")), put(ready / "save/R8PE/wiimario01", {});
        check(backup::finish() == "backup_not_whole" && read(g_at / "states/slot1.state") == words("a newer one") && read(g_at / "states/slot2.state") == words("old2") && nothing_left(), "a save state from after the restore stays when that is taken back");

        before_all(), put(stuck / "file", {}), fs::permissions(stuck, fs::perms::owner_read | fs::perms::owner_exec);
        std::vector<std::string> refused;
        backup::restore({false, true, false}, settings(), refused), fs::permissions(g_at / "save/restoring", fs::perms::owner_read | fs::perms::owner_exec);
        const bool only_states = backup::settle().empty() && fs::exists(ready / "files");
        lock(false), read_files({g_at / "in/none"});
        put(g_at / "in/wiimario03", game(33)), read_files({g_at / "in/wiimario03"});
        check(only_states && restore({true, false, false}) && read(g_at / "states/slot1.state") == words("new1"), "save states that were restored stay with the next restore");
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
    start();
    write(zip, {true, true, true});
    check(!backup::write_to(zip.string(), {}, "", (g_at / "note").string()).empty() && read_files({zip}).parts.save, "nor one of nothing, which leaves the one from before");
    check(!write(g_at / "nothing.zip", {}).empty(), "nor of nothing into an open file");
    check(backup::read_kept("before-20260101-000000").error == "restore_unreadable", "an earlier save that is gone cannot be brought back");
#ifndef _WIN32
    if (geteuid() == 0) {
        printf("NOT TESTED as root: folders that are closed\n");
        return;
    }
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
    const fs::path waits = g_at / "save/restored/save/R8PE", zip = g_at / "all.zip";
    const auto prepare = [&] {
        start_with({5, 6, 7, 8});
        write(zip, {true, false, false});
        put(file(0), game(9));
        read_files({zip}), restore({true, false, false});
    };
    const auto refused = [&](const std::string& what) {
        check(backup::finish() == "backup_not_whole" && levels() == Levels{9, 6, 7, 8} && sets() == 0 && !fs::exists(g_at / "save/restored") && !fs::exists(g_at / "save/restoring") && finish(), what);
    };
#ifdef __linux__
    g_flushed.clear(), prepare();
    bool all = true;
    for (const char* name : {"R8PE/wiimario00", "R8PE/wiimario01", "R8PE/wiimario02", "R8PE/wiimario03", "R8PE/banner.bin", "R8PE"}) all &= g_flushed.contains(fs::weakly_canonical(g_at / "save/restoring/save" / name).string());
    check(all, "the device has the restored files before they take their place");
    g_flushed.clear();
    const fs::path at = fs::weakly_canonical(g_at / "save");
    check(finish() && g_flushed.contains((at / "restored/save").string()) && g_flushed.contains(at.string()),
          "and each folder that a save leaves or comes to");
#endif
    prepare(), put(waits / "wiimario00", {});
    refused("a restored file that is empty is not used");
    prepare(), put(waits / "wiimario02", Bytes(save_file::kSize));
    refused("nor one of zeros");
    prepare(), fs::remove(waits / "wiimario03");
    refused("nor a save that lacks a file");
    prepare(), put(waits / "banner.bin", words("ban"));
    refused("nor one with a short banner");
    prepare(), put(g_at / "save/restored/files", {});
    refused("nor one whose list is gone");
    prepare(), put(file(3), {});  // a damaged one in use goes on with the others when the backup has none for it
    put(g_at / "in/wiimario00", game(20));
    read_files({g_at / "in/wiimario00"});
    check(restore({true, false, false}) && finish() && levels() == Levels{20, 6, 7, -1}, "a file that the backup does not have stays as it is, also a damaged one");
}

// what a restore of everything changes: old, new, or a mixture
static std::string all_of_it() {
    const auto is = [](const char* name, const char* contents) { return read(g_at / name) == words(contents); };
    const bool same = is("states/slot4.state", "four") && !fs::exists(g_at / "states/slot4.png") && is("save/R8PE/backups/wiimario00.1", "earlier");
    if (same && is("states/slot1.state", "old1") && is("states/slot1.png", "oldp") && is("states/slot2.state", "old2") && is("states/slot2.png", "oldp") && !fs::exists(g_at / "states/slot3.state") &&
        !fs::exists(g_at / "states/slot3.png") && is("settings", "volume=1") && levels() == Levels{9, 8, 7, 6} && !fs::exists(g_at / "save/R8PP"))
        return "old";
    if (same && is("states/slot1.state", "new1") && is("states/slot1.png", "newp") && is("states/slot2.state", "new2") && !fs::exists(g_at / "states/slot2.png") && is("states/slot3.state", "new3") &&
        is("states/slot3.png", "newp") && is("settings", "volume=2") && levels() == Levels{20, 21, 22, 23} && read(g_at / "save/R8PP/wiimario00") == game(30))
        return "new";
    return "a mixture";
}

static void before_all() {
    start_with({20, 21, 22, 23});
    put(g_at / "save/R8PP/wiimario00", game(30));
    for (const char* n : {"1", "2", "3"}) put(g_at / "states" / ("slot" + std::string(n) + ".state"), words(("new" + std::string(n)).c_str()));
    put(g_at / "states/slot1.png", words("newp")), put(g_at / "states/slot3.png", words("newp")), put(g_at / "settings", words("volume=2"));
    write(g_at / "all.zip", {true, true, true});
    fs::remove_all(g_at / "states"), fs::remove_all(g_at / "save");
    for (int n = 0; n < 4; n++) put(file(n), game(9 - n));
    put(g_at / "save/R8PE/banner.bin", words("banner")), put(g_at / "save/R8PE/backups/wiimario00.1", words("earlier"));
    put(g_at / "states/slot1.state", words("old1")), put(g_at / "states/slot2.state", words("old2")), put(g_at / "states/slot4.state", words("four"));
    put(g_at / "states/slot1.png", words("oldp")), put(g_at / "states/slot2.png", words("oldp")), put(g_at / "settings", words("volume=1"));
    read_files({g_at / "all.zip"});
}

static bool nothing_left() {
    for (const std::string& name : names(g_at / "states"))
        if (name.find(".new") != name.npos || name.find(".old") != name.npos) return false;
    return !fs::exists(g_at / "save/restoring") && !fs::exists(g_at / "save/restored") && !fs::exists(g_at / "save/restore-done");
}

static void all_or_nothing() {
    before_all();
    check(all_of_it() == "old" && restore({true, true, true}) && finish() && all_of_it() == "new" && nothing_left(), "save, save states and settings come together");
    before_all();
    std::vector<std::string> refused;
    check(backup::restore({true, true, true}, settings(), refused).empty() && all_of_it() == "old", "all of it waits beside what is in use");
    fs::remove(g_at / "states/slot2.state.new");
    check(backup::settle() == "files_not_written" && all_of_it() == "old", "one save state that is not there");
    check(finish() && all_of_it() == "old" && nothing_left(), "and all stays as it was, also at the next start");
    before_all();
    backup::restore({true, true, true}, settings(), refused);
    check(fs::exists(g_at / "states/slot3.state.new") && finish() && all_of_it() == "old" && nothing_left(), "a restore that was cut short leaves nothing behind");
    before_all(), restore({true, true, true});
    put(g_at / "save/restored/save/R8PE/wiimario01", {});
    check(backup::finish() == "backup_not_whole" && all_of_it() == "old" && nothing_left(), "with a damaged save the save states and settings from before are back, too");
    before_all(), restore({true, true, true});
    put(g_at / "save/restored/save/R8PP/wiimario00", {});
    check(backup::finish() == "backup_not_whole" && all_of_it() == "old" && nothing_left(), "also when it is the save of another version of the game");
    before_all(), restore({false, true, false});
    check(nothing_left() && read(g_at / "states/slot3.state") == words("new3") && read(settings()) == words("volume=1") && levels() == Levels{9, 8, 7, 6}, "save states alone are there at once, without a new start");
    before_all();
    backup::use((g_at / "save").string(), (g_at / "states").string(), "settings.test", [](const std::string&) { return false; });
    check(backup::restore({true, true, true}, settings(), refused).empty() && backup::settle() == "restore_not_ended", "settings that cannot be written, neither the new nor the old ones");
    backup::use((g_at / "save").string(), (g_at / "states").string(), "settings.test", take_settings);
    put(settings(), words("volume=7"));
    check(finish() && read(settings()) == words("volume=1"), "and settings changed after it are lost at the next start, so nothing but that may follow");
    before_all();
    backup::use((g_at / "save").string(), (g_at / "states").string(), "settings.test", [](const std::string&) { return false; });
    check(restored({true, true, true}) == "restore_not_ended", "after the same again");
    backup::use((g_at / "save").string(), (g_at / "states").string(), "settings.test", take_settings);
    check(finish() && all_of_it() == "old" && nothing_left(), "are put back at the next start");
    before_all(), fs::remove_all(g_at / "save/R8PE");
    restore({true, true, true}), put(g_at / "save/restored/save/R8PE/wiimario01", {});
    check(backup::finish() == "backup_not_whole" && !fs::exists(g_at / "save/R8PE") && read(settings()) == words("volume=1") && nothing_left(), "a new installation has no save afterwards, as before");
}

static void at_every_step() {
#ifdef __linux__
    enum { Restore, Start };
    for (const Then then : {Then::End, Then::Fail, Then::FailOnce})
        for (const int when : {Restore, Start}) {
            int steps = 0, olds = 0, news = 0;
            std::string wrong;
            for (bool more = true; more && steps < 500; steps++) {
                before_all();
                if (when == Start) restore({true, true, true});
                std::string error;
                if (then == Then::End) {
                    fflush(stdout);
                    const pid_t child = fork();
                    if (!child) {
                        g_steps = steps, g_then = then;
                        when == Restore ? restored({true, true, true}) : backup::finish();
                        _exit(0);
                    }
                    int status = 0;
                    waitpid(child, &status, 0);
                    more = WEXITSTATUS(status) == 7;
                } else {
                    g_steps = steps, g_then = then;
                    error = when == Restore ? restored({true, true, true}) : backup::finish();
                    more = g_steps < 0;
                    g_then = Then::Nothing;
                    // what the player is told has to be so
                    if (!error.empty() && error != "restore_not_ended" && all_of_it() != "old") wrong += " " + std::to_string(steps) + ": told " + error;
                }
                backup::finish();
                const std::string is = all_of_it();
                olds += is == "old", news += is == "new";
                if (is == "a mixture" || !nothing_left() || (!error.empty() && error != "restore_not_ended" && is != "old")) wrong += " " + std::to_string(steps) + ": " + is + (nothing_left() ? "" : " with leftovers") + (error.empty() ? "" : " after " + error);
            }
            const char* what = then == Then::End ? "ended" : then == Then::Fail ? "without its drive from there on" : "one failure";
            check(wrong.empty() && news && (olds || when == Start) && steps > 10, std::string(when == Restore ? "a restore, " : "the start after it, ") + what + ", at each of " + std::to_string(steps) + " steps: all or nothing" + wrong);
        }
#endif
}

static void while_a_state_is_written() {
    before_all();
    put(g_at / "states/slot1.state.new", words("hal"));
    states::g_writes = true;
    std::thread game([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        fs::rename(g_at / "states/slot1.state.new", g_at / "states/slot1.state");
        states::g_writes = false;
    });
    const bool done = restore({false, true, false});
    const bool waited = !states::g_writes;
    game.join();
    check(done && waited && read(g_at / "states/slot1.state") == words("new1"), "a restore waits for a save state that is still written");
}

// the older one stays until the new one is whole
static void older_backup() {
    const fs::path zip = g_at / "all.zip", note = g_at / "note", part = g_at / "all.zip.new";
    const auto to_file = [&](const backup::Parts& parts) { return backup::write_to(zip.string(), parts, settings(), note.string()); };
    start_with({5, 0, 0, 0});
    put(settings(), words("volume=50")), put(zip, words("older"));
    fs::rename(g_at / "save", g_at / "pulled out");
    check(to_file({true, false, true}) == "backup_unreadable" && read(zip) == words("older") && !fs::exists(part) && !fs::exists(note), "a backup that fails leaves the older one");
    fs::rename(g_at / "pulled out", g_at / "save");
    check(to_file({true, false, true}).empty() && read_files({zip}).parts.save && !fs::exists(part) && !fs::exists(note), "a whole one takes its place");
    put(zip, words("older"));
#ifdef __linux__
    if (const pid_t child = fork()) waitpid(child, nullptr, 0);
    else {
        g_steps = 4, g_then = Then::End;  // the note is flushed, gets its name, which is flushed, and its folder, too
        to_file({true, false, false});
        _exit(0);
    }
    check(fs::exists(part) && read(zip) == words("older"), "one that is cut short, too");
    backup::remove_unfinished(note.string());
    check(!fs::exists(part) && !fs::exists(note) && read(zip) == words("older"), "and its half goes at the next start");
    const int whole = open(zip.string().c_str(), O_RDONLY), full = open("/dev/full", O_WRONLY), other = open((g_at / "copy").string().c_str(), O_WRONLY | O_CREAT, 0644);
    check(!backup::copy_over(whole, full), "a copy that the device does not take is none");
    lseek(whole, 0, SEEK_SET);
    check(backup::copy_over(whole, other) && read(g_at / "copy") == words("older"), "and one that it takes is whole");
    check(backup::has_room(other, 1000) && !backup::has_room(other, 1ull << 60), "the room is looked at before");
    close(whole), close(full), close(other);
#endif
}

static void of_files() {
    start_with({5, 0, 0, 0});
    put(g_at / "save/before-chapter5.R8PE/wiimario00", game(4)), put(g_at / "save/before-20261231-101112-2.R8PE/wiimario00", game(3));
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
    // files that cannot be read: an empty one stands for them in what Android copies
    put(nand / "52385045/data/wiimario03", {}), put(nand / "52385050/data/wiimario01", {});
    const auto part = backup::read_folder((g_at / "dolphin").string());
    check(part.error.empty() && part.damaged == std::vector<int>{4} && restore({true, false, false}) && finish() && levels()[0] == 31 && levels()[2] == 32, "a save that cannot be read is told, if it is one of this game");
    const fs::path alone = g_at / "alone";
    put(alone / "a/wiimario00", {});
    check(backup::read_folder(alone.string()).error == "restore_unreadable", "one that is all there is");
    fs::remove_all(alone), put(alone / "title/R8PE/data.bin", {});
    const auto card = backup::read_folder(alone.string());
    check(card.error == "backup_nothing_read" && card.left_out() == "data.bin", "and that of an SD card");
    fs::remove_all(alone), put(alone / "title/R8PE/DATA.BIN", bin);
    check(backup::read_folder(alone.string()).error == "backup_wii_key", "its name may be in large letters");
    put(alone / "title/R8PE/monkey.pdf", Bytes(2 << 20));
    check(backup::read_folder(alone.string()).error == "backup_wii_key", "a large file with such a name is no key");
    put(alone / "title/R8PE/key.bin", {});
    check(backup::read_folder(alone.string()).left_out() == "key.bin", "a key that cannot be read is told");
    fs::remove_all(alone), put(alone / "title/RMGE/data.bin", {});
    check(backup::read_folder(alone.string()).error == "backup_nothing_read", "whosever it is");
    put(alone / "title/RMGE/data.bin", words("another game"));
    check(backup::read_folder(alone.string()).error == "backup_nothing_folder", "one that can be read and is of another game is no save");
#ifndef _WIN32
    if (geteuid()) {
        put(alone / "b/wiimario00", game(33)), put(alone / "b/wiimario02", game(34)), chmod((alone / "b/wiimario02").string().c_str(), 0);
        const auto refused = backup::read_folder(alone.string());
        check(refused.error.empty() && refused.damaged == std::vector<int>{3}, "nor does a file without the right to read it keep the others out");
        fs::create_directories(alone / "closed"), chmod((alone / "closed").string().c_str(), 0);
        const auto beside = backup::read_folder(alone.string());
        check(beside.error.empty() && beside.left_out() == "3, closed/", "a folder that cannot be read is told beside a save that was found");
        chmod((alone / "closed").string().c_str(), 0700), fs::remove_all(alone / "closed");
        fs::remove_all(alone / "b"), fs::create_directories(alone / "c"), chmod((alone / "c").string().c_str(), 0);
        check(backup::read_folder(alone.string()).error == "backup_nothing_read", "a folder that cannot be read is told when nothing is found");
        chmod((alone / "c").string().c_str(), 0700);
    }
#endif
    put(alone / "x", game(35));
    const int good = open((alone / "x").string().c_str(), O_RDONLY);
    const auto picked = backup::read({{"wiimario00", good}, {"wiimario01", -1}});
    check(picked.error.empty() && picked.parts.save && picked.damaged == std::vector<int>{2}, "single files: one that cannot be read is told");
    close(good);
    check(backup::read({{"wiimario01", -1}}).error == "restore_unreadable" && backup::read({{"data.bin", -1}}).left_out() == "data.bin" && backup::read({{"a.zip", -1}}).error == "backup_nothing_files", "and when it is the only one");
    const int again = open((alone / "x").string().c_str(), O_RDONLY);
    const auto mixed = backup::read({{"wiimario00", again}, {"slot1.png", -1}, {"wiimario03", -1}});
    close(again);
    check(mixed.error.empty() && mixed.parts.save && mixed.left_out() == "4, slot1.png", "a picture that cannot be read keeps nothing else out");
    fs::remove_all(nand / "52385045"), fs::remove(nand / "52385050/data/wiimario01");
    const auto other = backup::read_folder((g_at / "dolphin").string());
    check(other.error.empty() && other.other == "R8PP" && restore({true, false, false}) && finish() && levels()[0] == 30, "or that of another version of it");
    check(backup::read_folder((g_at / "in").string()).error == "backup_wii_wrong_key" && backup::read_folder((g_at / "states").string()).error == "backup_nothing_folder", "a folder of an SD card, and one without a save");
}

static void before_a_changed_copy() {
    const auto whole = [] {
        auto all = backup::kept();
        std::erase_if(all, [](const backup::Kept& k) { return !k.whole; });
        return all;
    };
    const size_t others = whole().size();
    fs::remove_all(g_at / "save" / "R8PE");
    check(backup::keep_save() && whole().size() == others, "without a save there is nothing to keep");
    start_with({5, 0, 7, 0});
#ifdef __linux__
    g_steps = 0, g_then = Then::FailOnce;
    check(!backup::keep_save() && whole().empty(), "a save that could not be kept is said, and leaves no half");
    g_then = Then::Nothing;
#endif
    check(backup::keep_save() && whole().size() == 1 && whole()[0].files.size() == 2 && whole()[0].files[1].look.level == 7, "before a changed copy of the game runs, the whole save is kept");
    check(backup::keep_save() && whole().size() == 1, "once");
}

int main(int argc, char** argv) {
    if (argc < 2) return printf("backup_test NEW_FOLDER\n"), 2;
    g_at = fs::path(argv[1]) / "app";
    backup::use((g_at / "save").string(), (g_at / "states").string(), "settings.test", take_settings);
    backup::play("R8PE");
    whole_backup();
    whole_backup_once();
    single_files();
    damaged_zips();
    interrupted();
    unreadable();
    not_whole();
    all_or_nothing();
    at_every_step();
    while_a_state_is_written();
    older_backup();
    of_files();
    from_consoles();
    before_a_changed_copy();
    fs::remove_all(argv[1]);
    printf("%s\n", g_failed ? "FAILED" : "all ok");
    return g_failed != 0;
}
