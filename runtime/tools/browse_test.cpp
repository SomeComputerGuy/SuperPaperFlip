// The app's own list of files, network drives, the copy of a game from one, and Steam's menu over the game. Part of menu_test
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "desktop/browse.h"
#include "desktop/controls.h"
#include "desktop/network_drives.h"
#include "desktop/options.h"
#include "desktop/places.h"
#include "desktop/steam_overlay.h"
#include "disc/files.h"
#include "folders.h"

namespace fs = std::filesystem;
using namespace desktop;
using Check = void (*)(bool ok, const char* what);

static bool g_game_mode = false;
bool g_steam_open = false;  // menu_controls_test.cpp has it too

namespace desktop::steam_overlay {
bool game_mode() { return g_game_mode; }
bool open() { return g_steam_open; }
}  // namespace desktop::steam_overlay
namespace desktop::places {
bool in_flatpak() { return false; }
std::string shown(const fs::path& path) { return path.string(); }
folders::Places& all() {
    static folders::Places places;
    return places;
}
}  // namespace desktop::places

static void put(const fs::path& path, const std::string& words = "x") {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << words;
}

static std::string names(const browse::Page& page) {
    std::string all;
    for (const browse::Entry& e : page.entries) all += (all.empty() ? "" : " ") + e.name + (e.folder ? "/" : e.here ? "!" : "");
    return all;
}

static browse::Page read(const fs::path& folder, const browse::Question& question) {
    browse::Page page = browse::look(folder, question);
    for (int i = 0; page.late && i < 500; i++) SDL_Delay(10), page = browse::look(folder, question);
    return page;
}

static void network(Check check, [[maybe_unused]] const fs::path& at) {
    // (not /home: on a Mac that is a link)
    std::istringstream mounts(
        "22 1 259:2 / / rw,relatime shared:1 - ext4 /dev/nvme0n1p2 rw\n"
        "30 22 0:40 / /mnt/nas rw,relatime shared:9 - nfs4 nas:/all rw\n"
        "31 22 0:41 / /net rw,relatime shared:10 - autofs systemd-1 rw\n"
        "32 22 0:42 / /media/two\\040words rw shared:11 master:2 - cifs //nas/b rw\n"
        "33 22 0:43 / /people rw shared:12 - nfs nas:/people rw\n"
        "34 22 0:44 / /mnt/usb rw shared:13 - nfs nas:/old rw\n"
        "35 34 8:17 / /mnt/usb rw shared:14 - exfat /dev/sdb1 rw\n"
        "36 22 0:45 / /people/me/remote rw shared:15 - fuse.sshfs me@nas: rw\n"
        "37 22 0:46 / /people/me/vault rw shared:16 - fuse.gocryptfs /people/me/locked rw\n");
    const NetworkDrives drives = NetworkDrives::read(mounts, "/people/me");
    check(drives.find("/mnt/nas/games/game.rvz") == "/mnt/nas/games/game.rvz" && drives.find("/mnt/../mnt/nas/x") == "/mnt/nas/x", "a file on a network drive is known by its path");
    check(drives.find("/mnt/nasty/x").empty() && drives.find("/mnt/usb/x").empty(), "others are not, and neither is a drive in the same place");
    check(!drives.find("/media/two words/x").empty(), "a name with a space");
    check(drives.find("/people/me/x").empty() && !drives.find("/people/me/remote/x").empty(), "the home folder is never waited for, a drive in it is");
    check(drives.drive("/mnt/nas/games/x") == "/mnt/nas" && drives.drive("/net/server/x") == "/net/server" && drives.drive("/people/me/x").empty(), "what is asked is the drive, or the one that is made when touched");
    check(drives.network("/mnt/nas/x") && drives.network("/people/me/remote/x") && !drives.network("/people/me/vault/x") && !drives.find("/people/me/vault/x").empty() && !drives.network("/net/x"), "an encrypted folder is of this computer, but may hang as well");
#ifdef _WIN32
    check(drives.network("\\\\nas\\games\\a.iso") && drives.drive("\\\\nas\\games\\a.iso") == fs::path("\\\\nas\\games\\") && drives.find("\\\\?\\C:\\a.iso").empty(), "a path with the name of a server");
#else
    fs::create_directory_symlink("/mnt/nas/games", at / "link");
    fs::create_symlink(at / "link/game.rvz", at / "game.rvz");
    check(drives.find(at / "game.rvz") == "/mnt/nas/games/game.rvz", "a link to one is followed without touching the drive");
#endif
}

static void list(Check check, const fs::path& at) {
    for (const char* f : {"b.RVZ", "a.iso", "notes.txt", ".hidden.iso", "Folder/c.wbfs", ".secret/d.iso", "disc/sys/boot.bin", "saves/R8PE/wiimario00", "saves/slot1.state"}) put(at / f);
    browse::Question discs{.want = browse::Want::File, .endings = {"rvz", "iso", "wbfs"}, .discs = true};
    check(names(read(at, discs)) == "disc/ Folder/ saves/ a.iso b.RVZ", "the folders, then the files that fit, without the hidden ones");
    check(names(read(at / "disc", discs)) == "pick_folder! sys/", "an unpacked disc is chosen as a folder");
    check(read(at / "disc" / "sys", discs).note == "pick_empty" && read(at / "none", discs).note == "pick_gone", "a folder with nothing to choose and one that is gone say so");
    const browse::Question saves{.want = browse::Want::FileOrFolder, .endings = {"zip", "wiimario00", "state"}, .loose = {"wiimario00", "state"}};
    check(names(read(at / "saves", saves)) == "pick_folder! R8PE/ slot1.state" && names(read(at / "saves/R8PE", saves)) == "pick_folder! wiimario00", "save files can be taken as they lie together");
    check(names(read(at, {.want = browse::Want::NewPlace})) == "pick_folder! disc/ Folder/ saves/" && names(read(at / "Folder", {.want = browse::Want::Save})) == "pick_save!", "a place to write to shows only folders");
#ifdef __linux__
    fs::create_directories(at / "Downloads");
    SDL_Delay(2100);  // a list is that long not read again
    browse::Walk walk(discs);
    const browse::Page first = walk.page();
    check(first.where.empty() && first.entries.size() >= 1 && std::ranges::any_of(first.entries, [&](const browse::Entry& e) { return e.path == at; }), "it starts with the places");
    for (size_t i = 0; i < first.entries.size(); i++)
        if (first.entries[i].path == at) check(!walk.choose((int)i, first.entries[i]) && walk.up() && walk.line(first) == (int)i && !walk.choose((int)i, first.entries[i]), "a folder opens, and Back leads to where the player was");
    read(at, discs);
    const browse::Page page = walk.page();
    check(page.entries.size() == 6 && walk.choose(4, page.entries[4]) && page.entries[4].path == at / "a.iso", "a file is chosen");
    std::string seen;
    browse::search({{at, 1}}, [&](const fs::path& p, bool folder) { return seen += p.filename().string() + (folder ? "/ " : " "), folder && p.filename() == "saves" ? browse::Go::Past : browse::Go::On; });
    check(seen.find("c.wbfs") != seen.npos && seen.find("disc/ ") != seen.npos && seen.find("boot.bin") == seen.npos && seen.find("slot1") == seen.npos && seen.find("hidden") == seen.npos, "a search goes only as deep as it is told");
    check(!browse::away(at) && !browse::silent(at) && browse::answered(at), "a drive of the computer itself is never waited for");
#endif
    g_game_mode = true;
    check(browse::only_ours(), "in Game Mode there is no window of the system");
    g_game_mode = false;
}

static std::vector<std::string> parts(const fs::path& game) {
    std::vector<std::string> out;
    for (const fs::path& f : disc::files_of(game).files) out.push_back(f.generic_string());
    return out;
}

static void copies(Check check, const fs::path& at) {
    using Names = std::vector<std::string>;
    for (const char* f : {"g.iso", "g.iso.1", "g.iso.2", "g.iso.4", "h.part1.iso", "h.part2.iso", "k.wbfs", "k.wbf1", "k.wbf3", "l.rvz", "l.txt", "nfs/code/htk.bin", "nfs/content/hif_000000.nfs", "disc/sys/boot.bin", "disc/files/a", "disc/tmd.bin", "nfs/content/hif_000001.nfs", "nfs/content/b.mkv", "nfs/films/a.mkv", "disc/films/a.mkv", "flat/hif_000000.nfs", "flat/htk.bin", "flat/c.mkv"}) put(at / f, f);
    check(parts(at / "g.iso") == Names{"g.iso", "g.iso.1", "g.iso.2"} && parts(at / "k.wbfs") == Names{"k.wbfs", "k.wbf1"} && parts(at / "l.rvz") == Names{"l.rvz"}, "a split image is all of its parts");
    check(parts(at / "h.part1.iso") == Names{"h.part1.iso", "h.part2.iso"}, "numbered from one as well");
    const disc::Files title = disc::files_of(at / "nfs/content/hif_000000.nfs"), same = disc::files_of(at / "nfs/content"), whole = disc::files_of(at / "nfs");
    check(title.files == std::vector<fs::path>{"code/htk.bin", "content/hif_000000.nfs", "content/hif_000001.nfs"} && title.folder == at / "nfs" && title.game == "content/hif_000000.nfs" && same.game == "content" && whole.game.empty() && whole.files == title.files, "one of a Wii U title needs its key, and nothing else that lies there");
    check(parts(at / "flat") == Names{"hif_000000.nfs", "htk.bin"} && disc::files_of(at / "flat/hif_000000.nfs").folder == at / "flat", "the key can lie beside it");
    check(parts(at / "disc") == Names{"files/a", "sys/boot.bin", "tmd.bin"}, "an unpacked disc is a folder");

    const disc::Files all = disc::files_of(at / "g.iso");
    folders::Copy job{.kind = folders::Kind::States, .from = all.folder, .to = at / "made"};
    check(folders::copy_files(job, all.files) == folders::Result::Done && parts(at / "made/g.iso") == parts(at / "g.iso"), "it is copied with all of its parts");
    job = {.kind = folders::Kind::States, .from = at, .to = at / "stopped", .progress = [](uint64_t, uint64_t) { return false; }};
    check(folders::copy_files(job, {"l.rvz"}) == folders::Result::Stopped && !fs::exists(at / "stopped"), "a copy that is stopped leaves nothing");
    job.progress = [&](uint64_t done, uint64_t total) { return done != total || (put(at / "l.rvz", "another one"), true); };
    check(folders::copy_files(job, {"l.rvz"}) == folders::Result::Different && !fs::exists(at / "stopped"), "and neither does one of a file that changed meanwhile");
}

static void away(Check check, const fs::path& at) {
    using namespace folders;
    put(at / "data/folders", "save=" + (at / "drive/save").generic_string() + "\n");
    put(at / "drive/save/R8PE/wiimario00");
    Places places;
    places.read(at / "data/folders", at / "data", {}, false);
    places.mend();
    check(places.needed() == std::vector<fs::path>{at / "drive/save"} && !places.missing(Kind::Save), "the drives of the folders in use are known");
    static const fs::path drive = at / "drive";
    g_away = [](const fs::path& p) { return p.generic_string().starts_with(drive.generic_string()); };
    check(places.missing(Kind::Save) && !holds(Kind::Save, at / "drive/save") && !writable(at / "drive/save"), "a drive that does not answer counts as not there");
    g_away = nullptr;
    check(!places.missing(Kind::Save) && fs::exists(at / "drive/save/R8PE/wiimario00"), "until it does");
}

static void steam(Check check) {
    using steam_overlay::steam_has_input;
    constexpr uint32_t kSteam = 769, kGame = 480;
    check(!steam_has_input({}) && !steam_has_input({true, 0, 0}) && !steam_has_input({true, kGame, kGame}), "the controller is the game's");
    check(steam_has_input({true, kSteam, kGame}) && steam_has_input({true, kSteam, 0}) && steam_has_input({true, kGame + 1, kGame}), "but not while Steam's menu is open");
}

static void buttons(Check check) {
    button_names::Pad pad;
    pad.key = "browse test";
    const auto is = [](const pad_map::MenuButtons& c, int select, int back) { return c.select == select && c.back == back; };
    check(is(controls::in_menu(pad), SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST), "the lower button chooses if nothing is known about the letters");
    for (const auto style : {button_names::Style::Xbox, button_names::Style::PlayStation, button_names::Style::Nintendo}) {
        pad = button_names::like(style);
        pad.key = "browse test";
        const pad_map::Map usual = button_names::usual(pad);
        if (style != button_names::Style::Nintendo) check(is(controls::in_menu(pad), SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST) && usual.code[pad_map::kFlip] == SDL_GAMEPAD_BUTTON_WEST && usual.code[pad_map::kQuick] == SDL_GAMEPAD_BUTTON_NORTH, "Xbox and PlayStation: A or the cross chooses and jumps, X or the square flips");
        else check(is(controls::in_menu(pad), SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH) && usual == button_names::by_place(pad), "on one of Nintendo's it is the one with the A");
    }
    check(controls::choosing_hint({}, controls::in_menu({})).empty() && controls::choosing_hint(pad, controls::in_menu(pad)) == "pick_buttons", "without a controller no buttons are named");
}

void browsing(Check check) {
    std::error_code e;
    const fs::path at = fs::canonical(fs::temp_directory_path()) / ("superpaperflip-menu-test-" + std::to_string(SDL_GetPerformanceCounter()));
    for (const char* f : {"network", "list", "copies", "away"}) fs::create_directories(at / f);
#ifdef __linux__
    setenv("HOME", (at / "list").c_str(), 1);  // SDL looks at it only once
    setenv("XDG_CONFIG_HOME", (at / "list/.config").c_str(), 1);
#endif
    network(check, at / "network");
    list(check, at / "list");
    copies(check, at / "copies");
    away(check, at / "away");
    steam(check);
    buttons(check);
    fs::remove_all(at, e);
}
