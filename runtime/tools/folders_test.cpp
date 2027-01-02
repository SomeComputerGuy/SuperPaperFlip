// Folders of the player's own: copies, copies that were cut short, and what stays of the old ones: folders_test NEW_FOLDER
#include <chrono>
#include <cstddef>
#include <cstdio>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <sys/syscall.h>
#include <sys/wait.h>
#endif
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "desktop/settings_file.h"
#include "folders.h"
#include "recomp_table.h"
#include "runtime.h"
#include "vk/vk_compile_journal.h"

namespace fs = std::filesystem;
using namespace folders;

const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;
void log_msg(const char* format, ...) { (void)format; }

#ifdef __linux__
static std::set<std::string> g_flushed;  // by their names at that time
extern "C" int fsync(int file) {
    std::error_code e;
    g_flushed.insert(fs::path(fs::read_symlink("/proc/self/fd/" + std::to_string(file), e)).filename().string());
    return (int)syscall(SYS_fsync, file);
}
#endif

static int g_failed = 0;

static void check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    g_failed += !ok;
}

static void put(const fs::path& path, const std::string& words) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << words;
}

static std::string read(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static Places places(const fs::path& data) {
    Places p;
    p.load(data / "folders", data, {});
    return p;
}

static void deleting(const fs::path& at) {
    const fs::path data = at / "data", card = at / "card", usual = data / "save/R8PE/wiimario00", mine = card / "save/R8PE/wiimario00";
    const auto start = [&] {
        fs::remove_all(at);
        fs::create_directories(card);
        put(usual, "usual");
        put(card / "save/notes.txt", "the player's");
        put(card / "save/before-chapter5.R8PE/wiimario00", "the player's");
        put(card / "save/before-20260101-120000-2.R8PE/wiimario00", "before");
        put(mine, "mine");
        places(data).set(Kind::Save, card / "save");
    };
    const auto others = [&] { return read(card / "save/notes.txt") == "the player's" && read(card / "save/before-chapter5.R8PE/wiimario00") == "the player's"; };
    start();
    check(places(data).order(Kind::Save) && fs::exists(mine) && places(data).carry_out() && !fs::exists(mine) && !fs::exists(card / "save/before-20260101-120000-2.R8PE") && fs::exists(usual), "the save is deleted at the next start");
    check(others(), "with a copy that the player made beside it left alone");
    put(mine, "new");
    check(places(data).carry_out() && fs::exists(mine), "once only");

    start();
    places(data).order(Kind::Save);
    fs::rename(card, at / "away");
    check(places(data).carry_out(), "without its card there is nothing to delete");
    check(places(data).set(Kind::Save, data / "save") && places(data).carry_out() && read(usual) == "usual", "the order is not for the folder that is chosen instead");
    fs::rename(at / "away", card);
    check(places(data).carry_out() && fs::exists(mine), "and is given up with that");

    start();
    places(data).order(Kind::Save);
    put(data / "folders", "");  // chosen some other way
    check(places(data).carry_out() && fs::exists(usual) && fs::exists(mine), "an order for a folder that is not in use is none");

    start();
    places(data).order(Kind::Save);
    fs::rename(card, at / "away");
    places(data).carry_out();
    fs::rename(at / "away", card);
    check(places(data).carry_out() && !fs::exists(mine) && others(), "it waits for its card");

#ifndef _WIN32
    if (geteuid() != 0) {
        start();
        places(data).order(Kind::Save);
        fs::permissions(data, fs::perms::owner_read | fs::perms::owner_exec);
        const bool said = !places(data).carry_out(), left = read(mine) == "mine";
        put(mine, "new");
        fs::permissions(data, fs::perms::owner_all);
        check(said && left, "an order that cannot be taken back is not carried out");
    }
#endif

    // an old folder
    start();
    places(data).set(Kind::Save, data / "save");
    std::vector<Old> old = places(data).old();
    fs::remove(mine);  // cut short here
    check(old.size() == 1 && places(data).old().size() == 1 && others(), "a folder that is half deleted stays in the list, with the files that are not ours in their place");
    check(places(data).order(old[0]) && places(data).carry_out() && !fs::exists(card / "save/before-20260101-120000-2.R8PE") && places(data).old().empty() && others(), "the next start ends it");
    put(mine, "new");
    check(places(data).carry_out() && fs::exists(mine), "once");

    start();
    places(data).set(Kind::Save, data / "save");
    Places all = places(data);
    old = all.old();
    fs::rename(card, at / "away");
    const bool gone = all.drop_old(old[0]);
    fs::rename(at / "away", card);
    check(!gone && places(data).old().size() == 1 && places(data).carry_out() && fs::exists(mine), "without its card an old folder is not deleted, and stays in the list");
}

// a copy that ends between its two changes of names, and what is among the save states
static void cut_short(const fs::path& at) {
    const fs::path data = at / "data", card = at / "card", there = card / "save/R8PE/wiimario00", aside = card / "save-before-20260101-120000";
    const auto start = [&] {
        fs::remove_all(at);
        put(data / "save/R8PE/wiimario00", "mine");
        put(there, "theirs");
        put(data / "folders", "part=save|" + (card / "save").generic_string() + "\naside=" + aside.generic_string() + "\n");
        fs::rename(card / "save", aside);
        put(card / "save-copying/R8PE/wiimario00", "mine");
    };
    start();
    check(places(data).old().empty() && read(there) == "theirs" && !fs::exists(aside) && !fs::exists(card / "save-copying"), "what was in the folder before a copy that was cut short is back");
    start();
    fs::rename(card / "save-copying", card / "save");
    const auto old = places(data).old();
    check(read(there) == "mine" && old.size() == 1 && old[0].at == aside, "or known, when the copy has taken its place");
    check(places(data).old().size() == 1 && read(data / "folders").find("aside=") == std::string::npos, "from then on");
    start();
    fs::rename(card, at / "away");
    places(data);
    fs::rename(at / "away", card);
    check(places(data).old().empty() && read(there) == "theirs", "also when the card comes back later");
    start();
    const std::string before = read(data / "folders");
    static int asked = 0;
    folders::g_away = [](const fs::path& path) { return path.generic_string().find("/card/save") != std::string::npos && asked++ > 0; };
    places(data);
    folders::g_away = nullptr;
    check(read(data / "folders") == before, "a drive that is given up meanwhile: the list stays as it is");

    fs::remove_all(at);
    for (const char* name : {"slot5.state", "auto1.state", "auto2.png", "last.state", "slot1.state.new", "slot2.new.png", "last.state.new", "slot3.state.old", "slot3.old.png", "slot6.state", "notes.txt"}) put(data / "states" / name, name);
    fs::create_directories(card);
    Copy copy;
    check(places(data).run({Kind::States, true, card / "states"}, copy) == Result::Done && fs::exists(card / "states/slot5.state") && fs::exists(card / "states/auto1.state") && fs::exists(card / "states/auto2.png") &&
              fs::exists(card / "states/last.state") && !fs::exists(card / "states/slot1.state.new"), "the automatic save states move with the others, unfinished ones do not");
    check(places(data).drop_old(places(data).old().at(0)) && fs::exists(data / "states/notes.txt") && fs::exists(data / "states/slot6.state") && std::distance(fs::directory_iterator(data / "states"), {}) == 2, "all of them are deleted with the old folder");
    Places all;
    all.load(data / "folders", data, {at / "cache"});
    check(all.of_app(data / "all.zip") && all.of_app(at / "cache/x/all.zip") && !all.of_app(card / "all.zip"), "the app's own folders are known: no place for a backup");
}

// the list of folders cannot be written
static void full_device([[maybe_unused]] const fs::path& at) {
#ifndef _WIN32
    if (geteuid() == 0) {
        printf("NOT TESTED as root: folders that are closed\n");
        return;
    }
    const fs::path data = at / "data";
    put(data / "save/R8PE/wiimario00", "mine");
    fs::create_directories(at / "card");
    places(data).want({Kind::Save, true, at / "card/save"});
    fs::permissions(data, fs::perms::owner_read | fs::perms::owner_exec);
    Places all = places(data);
    Job job;
    check(all.take(job) == Waits::Stuck && job.to == at / "card/save", "a copy that cannot be taken off the list is not passed over");
    Copy copy;
    check(all.run(job, copy) == Result::NotNoted && !fs::exists(at / "card/save") && all.at(Kind::Save) == data / "save", "nor is it made");
    check(!all.order(Kind::Save) && !all.set(Kind::Save, at / "card/save"), "neither is anything else that cannot be noted");
    fs::permissions(data, fs::perms::owner_all);
#endif
}

static void settings(const fs::path& at) {
    using desktop::SettingsFile;
#ifdef __linux__
    g_flushed.clear();
#endif
    constexpr std::chrono::seconds kPatience{5};
    const auto is = [](const SettingsFile& s, const char* name, const char* value) { return s.find(name) && *s.find(name) == value; };
    const std::string own = (at / "data/this-computer").string(), usual = (at / "data/settings").string(), synced = (at / "synced/settings").string();
    put(usual, "volume=50\ngame=/here/game.iso\ndelete_save=1\nremove_game=1\n");
    SettingsFile s;
    s.use_own(own, usual), s.load(usual);
    check(is(s, "game", "/here/game.iso") && is(s, "volume", "50") && !s.find("remove_game") && read(usual) == "volume=50\n", "what is for this computer moves to a file of its own");
#ifdef __linux__
    check(g_flushed.contains("this-computer.new") && g_flushed.contains("settings.new"), "and the device has both before they take the place of the others");
    g_flushed.clear();
    s.set("game", "/here/game.iso");
    check(g_flushed.contains("this-computer.new"), "also later");
#endif
    put(synced, "volume=70\ngame=/there/game.iso\ndelete_save=1\nremove_game=1\n");
    s.load(synced);
    check(is(s, "volume", "70") && is(s, "game", "/here/game.iso") && !s.find("delete_save") && !s.find("remove_game"), "settings from another computer bring neither its game nor its orders");
    check(s.set("remove_game", "1") && s.set("game", "") && s.set("volume", "80") && s.written(kPatience) && read(synced) == "volume=80\n", "and are not given any");
    const std::string other = (at / "other/settings").string();
    put(other, "");
    s.set("volume", "81"), s.load(other), s.set("volume", "60");
    check(s.written(kPatience) && read(synced) == "volume=81\n" && read(other) == "volume=60\n", "each file gets its own, also when another one is taken at once");
    s.load(synced), s.set("volume", "80"), s.written(kPatience);
    check(s.set("fg_risk_ok", "1") && s.written(kPatience) && s.copy_to((at / "backup").string()) && read(at / "backup") == "volume=80\n" && read(synced) == "volume=80\n", "what was accepted for this graphics chip stays here, a backup does not have it");
    put(at / "restored", "volume=80\nfg_risk_ok=1\n");
    s.forget("fg_risk_ok");
    check(s.take((at / "restored").string()) && !s.find("fg_risk_ok"), "nor is it taken from one");
#ifndef _WIN32
    {
        // a file whose drive does not answer
        const std::string asleep = (at / "asleep").string();
        mkfifo((asleep + ".new").c_str(), 0600);
        SettingsFile waits;
        waits.use_own((at / "asleep-own").string(), asleep), waits.load(asleep);
        const auto start = std::chrono::steady_clock::now();
        waits.set("volume", "1"), waits.set("volume", "2");
        check(is(waits, "volume", "2") && !waits.written(std::chrono::milliseconds(50)) && std::chrono::steady_clock::now() - start < std::chrono::seconds(2), "nobody waits for a drive that is asleep");
        std::string first;
        std::ifstream(asleep + ".new") >> first;
        check(first.starts_with("volume="), "and when it is awake, it gets them");
    }
#endif
    SettingsFile next;
    next.use_own(own, synced), next.load(synced);
    check(is(next, "remove_game", "1") && is(next, "game", "") && is(next, "volume", "80"), "the next start has them all");
    put(at / "restored", "volume=20\ngame=/there/game.iso\n");
    check(next.take((at / "restored").string()) && is(next, "volume", "20") && is(next, "game", "") && read(synced) == "volume=20\n", "settings of a backup");
    check(!next.take((at / "nothing").string()) && is(next, "volume", "20"), "those that cannot be read change nothing");
    next.set("game", "/here/game.iso"), next.set("fg_risk_ok", "1"), next.set("reset_settings", "1");
    check(next.clear({"game", "reset_settings"}) && next.written(kPatience) && read(synced).empty() && read(own) == "game=/here/game.iso\nreset_settings=1\n", "all are reset but those that stay, and the order until the rest is written");
    next.set("volume", "20"), next.forget("reset_settings"), next.written(kPatience);
#ifndef _WIN32
    if (geteuid() == 0) {
        printf("NOT TESTED as root: folders that are closed\n");
        return;
    }
    fs::permissions(at / "synced", fs::perms::owner_read | fs::perms::owner_exec);
    put(at / "restored", "volume=30\n");
    check(!next.take((at / "restored").string()) && is(next, "volume", "20") && !(next.set("volume", "5") && next.written(kPatience)), "nor those that cannot be written");
    fs::permissions(at / "synced", fs::perms::owner_all);

    for (const std::string& file : {synced, own}) {
        const std::string before = read(file);
        fs::permissions(file, fs::perms::none);
        SettingsFile closed;
        closed.use_own(own, synced), closed.load(synced);
        check(!(closed.set(file == own ? "game" : "volume", "9") && closed.written(kPatience)), "one that is there but cannot be read takes no change");
        fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
        check(!before.empty() && read(file) == before, "and stays as it is");
    }
#endif
}

#ifdef __linux__
// A program ends in the driver's hands, while it makes a pipeline and after it has made that one's shaders.
void journal(const std::string& at) {
    using namespace gfx::compile_journal;
    const auto dies = [&](Type type, uint64_t id) {
        if (const pid_t child = fork()) return (void)waitpid(child, nullptr, 0);
        open(at, "driver");
        const Scope pipeline(type, id);
        { const Scope shader(kModule, 7); }
        superpaperflip_compile_journal_on_crash();
        _exit(0);
    };
    const auto shader_dies = [&](uint64_t id) {
        if (const pid_t child = fork()) return (void)waitpid(child, nullptr, 0);
        open(at, "driver");
        const Scope shader(kFastModule, id);
        superpaperflip_compile_journal_on_crash();
        _exit(0);
    };
    dies(kFast, 42), dies(kPipeline, 1), dies(kPipeline, 2);
    shader_dies(8), shader_dies(9);
    check(open(at, "driver") == 3, "only the fast pipelines and their shaders count for leaving out all of them");
    check(left_out(kFastModule, 9) && !left_out(kModule, 9), "a shader of a fast pipeline is left out there");
    check(left_out(kFast, 42) && left_out(kPipeline, 2) && !left_out(kModule, 7), "the next start leaves out each pipeline of which the driver died");
}
#endif

int main(int argc, char** argv) {
    if (argc != 2) return fprintf(stderr, "usage: folders_test NEW_FOLDER\n"), 2;
    const fs::path at = fs::absolute(argv[1]), data = at / "data", list = data / "folders", card = at / "card", other = at / "other";
    fs::remove_all(at);
    for (const fs::path& f : {data, card, other}) fs::create_directories(f);
    put(data / "save/R8PE/wiimario00", "mine");
    put(data / "save/R8PE/banner.bin", "banner");
    put(data / "save/R8PE/backups/wiimario00.1", "earlier");
    put(data / "save/before-20260101-120000.R8PE/wiimario00", "before");
    put(data / "save/notes.txt", "not ours");
    put(data / "states/slot1.state", "state");
    put(data / "states/slot1.png", "picture");
    const auto load = [&] {
        Places p;
        p.load(list, data, {at / "closed"});
        return p;
    };

#ifdef __linux__
    journal((at / "journal").string());
#endif
    Places all = load();
    check(!all.custom(Kind::Save) && all.at(Kind::Save) == data / "save" && !all.missing(Kind::Save), "without a choice all is in the usual folder");
    check(all.fit(Kind::Save, card / "save") == Fit::Good, "a folder on a card can be used");
    check(all.fit(Kind::Save, data / "save") == Fit::Same, "the one in use is known");
    check(all.fit(Kind::Save, data / "save/R8PE/save") == Fit::Inside && all.fit(Kind::States, data / "save/states") == Fit::Inside && all.fit(Kind::Save, at / "closed/save") == Fit::Inside,
          "none is inside another");
    check(all.fit(Kind::Save, at / "nowhere/save") == Fit::NotWritable, "nor on a drive that is not there");

    Copy copy;
    copy.progress = [](uint64_t done, uint64_t) { return done < 8; };
    check(all.run({Kind::Save, true, card / "save"}, copy) == Result::Stopped && !fs::exists(card / "save") && fs::is_empty(card) && load().at(Kind::Save) == data / "save", "a stopped copy leaves nothing");

    check(all.want({Kind::Save, true, card / "save"}), "a copy waits for the next start");
    all = load();
    Job job;
    check(all.take(job) == Waits::Job && job.kind == Kind::Save && job.copy && job.to == card / "save" && load().take(job) == Waits::Nothing, "it is made once");
    copy = {};
    check(all.run({Kind::Save, true, card / "save"}, copy) == Result::Done && load().at(Kind::Save) == card / "save", "the copy is used");
    check(read(card / "save/R8PE/wiimario00") == "mine" && read(card / "save/R8PE/backups/wiimario00.1") == "earlier" && read(card / "save/before-20260101-120000.R8PE/wiimario00") == "before" &&
              !fs::exists(card / "save/notes.txt"), "with the earlier saves, and only what is ours");
    check(read(data / "save/R8PE/wiimario00") == "mine" && load().old().size() == 1, "the old ones stay, and are known");

    put(list, read(list) + "part=save|" + (other / "save").generic_string() + "\n");
    put(other / "save-copying/R8PE/wiimario00", "hal");
    all = load();
    check(!fs::exists(other / "save-copying") && all.at(Kind::Save) == card / "save" && read(list).find("part=") == std::string::npos, "a copy that was cut short goes at the next start");

    put(other / "save/R8PE/wiimario00", "theirs");
    put(other / "save/notes.txt", "theirs too");
    copy = {};
    check(all.run({Kind::Save, true, other / "save"}, copy) == Result::Done && read(other / "save/R8PE/wiimario00") == "mine", "a copy over files that are there");
    check(!copy.kept.empty() && read(fs::path(copy.kept) / "R8PE/wiimario00") == "theirs", "keeps them under another name");
    check(read(other / "save/notes.txt") == "theirs too" && !fs::exists(fs::path(copy.kept) / "notes.txt"), "and leaves others where they are");
    check(load().old().size() == 3, "all three old ones are known");
    for (const Old& old : load().old()) check(all.drop_old(old), "an old one is deleted");
    check(!fs::exists(card / "save") && read(data / "save/notes.txt") == "not ours" && !fs::exists(data / "save/R8PE") && load().old().empty(), "but not what is not ours");

    fs::rename(other, at / "away");
    all = load();
    check(all.missing(Kind::Save) && !fs::exists(other), "a drive that is not there is told, and nothing is made in its place");
    fs::rename(at / "away", other);
    check(!load().missing(Kind::Save), "until it is back");
    check(all.set(Kind::Save, all.standard(Kind::Save)) && !load().custom(Kind::Save), "the usual folder can be used again");

    check(all.run({Kind::States, true, card / "states"}, copy) == Result::Done && read(card / "states/slot1.state") == "state" && load().at(Kind::States) == card / "states", "save states");
    all = load();
    check(!all.order(Kind::States, [] { return true; }) && load().carry_out() && fs::exists(card / "states/slot1.state"), "an order that the player takes back while the folders are read is none");
    check(all.order(Kind::States) && all.take_back() && load().carry_out() && fs::exists(card / "states/slot1.state"), "nor is one that was taken back after it was noted");
    check(all.order(Kind::States) && load().carry_out() && fs::is_directory(card / "states") && fs::is_empty(card / "states") && !fs::exists(data / "states/slot1.state"), "all of them can be removed");

    Places moved;
    moved.load(list, data, {}, true);
    check(moved.set(Kind::Settings, at / "settings") && read(list).find(at.generic_string()) == std::string::npos, "a portable copy notes no whole paths");
    fs::rename(at, at.string() + "-2");
    moved.load(at.string() + "-2/data/folders", at.string() + "-2/data", {}, true);
    check(moved.at(Kind::States) == fs::path(at.string() + "-2") / "card/states", "so its folder can be moved");
    fs::rename(at.string() + "-2", at);
    deleting(at / "deleting");
    cut_short(at / "cut short");
    full_device(at / "full");
    settings(at / "settings test");
    printf(g_failed ? "%d failed\n" : "all ok\n", g_failed);
    return g_failed != 0;
}
