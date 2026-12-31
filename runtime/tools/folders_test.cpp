// Folders of the player's own: copies, copies that were cut short, and what stays of the old ones: folders_test NEW_FOLDER
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "folders.h"
#include "recomp_table.h"
#include "runtime.h"

namespace fs = std::filesystem;
using namespace folders;

const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;
void log_msg(const char* format, ...) { (void)format; }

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

int main(int argc, char** argv) {
    if (argc != 2) return fprintf(stderr, "usage: folders_test NEW_FOLDER\n"), 2;
    const fs::path at = fs::absolute(argv[1]), data = at / "data", list = data / "folders", card = at / "card", other = at / "other";
    fs::remove_all(at);
    for (const fs::path& f : {data, card, other}) fs::create_directories(f);
    put(data / "save/R8PE/wiimario00", "mine");
    put(data / "save/R8PE/banner.bin", "banner");
    put(data / "save/R8PE/backups/wiimario00.1", "earlier");
    put(data / "save/before-20260101-120000/R8PE/wiimario00", "before");
    put(data / "save/notes.txt", "not ours");
    put(data / "states/slot1.state", "state");
    put(data / "states/slot1.png", "picture");
    const auto load = [&] {
        Places p;
        p.load(list, data, {at / "closed"});
        return p;
    };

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
    check(all.take(job) && job.kind == Kind::Save && job.copy && job.to == card / "save" && !load().take(job), "it is made once");
    copy = {};
    check(all.run({Kind::Save, true, card / "save"}, copy) == Result::Done && load().at(Kind::Save) == card / "save", "the copy is used");
    check(read(card / "save/R8PE/wiimario00") == "mine" && read(card / "save/R8PE/backups/wiimario00.1") == "earlier" && read(card / "save/before-20260101-120000/R8PE/wiimario00") == "before" &&
              !fs::exists(card / "save/notes.txt"), "with the earlier saves, and only what is ours");
    check(read(data / "save/R8PE/wiimario00") == "mine" && load().old().size() == 1, "the old ones stay, and are known");

    put(list, read(list) + "part=save|" + (other / "save").generic_string() + "\n");
    put(other / "save-copying/R8PE/wiimario00", "hal");
    all = load();
    check(!fs::exists(other / "save-copying") && all.at(Kind::Save) == card / "save" && read(list).find("part=") == std::string::npos, "a copy that was cut short goes at the next start");

    put(other / "save/R8PE/wiimario00", "theirs");
    copy = {};
    check(all.run({Kind::Save, true, other / "save"}, copy) == Result::Done && read(other / "save/R8PE/wiimario00") == "mine", "a copy over files that are there");
    check(!copy.kept.empty() && read(fs::path(copy.kept) / "R8PE/wiimario00") == "theirs", "keeps them under another name");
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
    check(all.remove_states() && fs::is_directory(card / "states") && fs::is_empty(card / "states") && !fs::exists(data / "states/slot1.state"), "all of them can be removed");

    Places moved;
    moved.load(list, data, {}, true);
    check(moved.set(Kind::Settings, at / "settings") && read(list).find(at.generic_string()) == std::string::npos, "a portable copy notes no whole paths");
    fs::rename(at, at.string() + "-2");
    moved.load(at.string() + "-2/data/folders", at.string() + "-2/data", {}, true);
    check(moved.at(Kind::States) == fs::path(at.string() + "-2") / "card/states", "so its folder can be moved");
    fs::rename(at.string() + "-2", at);
    printf(g_failed ? "%d failed\n" : "all ok\n", g_failed);
    return g_failed != 0;
}
