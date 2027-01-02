#include "backup.h"

#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <sys/statvfs.h>
#endif
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <thread>

#include "gx/hash.h"
#include "runtime.h"
#include "state_names.h"
#include "states.h"
#include "system/saves.h"
#include "system/wii_save.h"

namespace backup {
namespace {

namespace fs = std::filesystem;
namespace saves = console::saves;
namespace save_file = console::save_file;
using Bytes = std::vector<uint8_t>;

constexpr uint64_t kSaveFile = 1 << 20, kState = 512ull << 20, kAll = states::kSlots * kState + (64 << 20);
constexpr size_t kPart = 1 << 20;
constexpr int kMaxEntries = 2048, kMaxFolders = 4000, kTime = 15;
constexpr const char *kGames[] = {"R8PE", "R8PP", "R8PJ", "R8PK"}, *kBanner = "banner.bin", *kHistory = "backups", *kBefore = "before-", *kIncoming = "restoring", *kReady = "restored", *kDone = "restore-done", *kList = "files", *kSettings = "settings", *kSettingsNow = "settings-before";

std::string g_saves, g_states, g_settings, g_game;
std::function<bool(const std::string&)> g_take;

fs::path incoming() { return fs::path(g_saves) / kIncoming; }
fs::path ready() { return fs::path(g_saves) / kReady; }
fs::path done() { return fs::path(g_saves) / kDone; }  // what is left of an ended one, for nothing any more
bool known(const std::string& game) { return std::find(std::begin(kGames), std::end(kGames), game) != std::end(kGames); }
bool of_game(const std::string& name) { return save_file::is_one(name) || name == kBanner; }
int state_slot(const std::string& name) {
    const size_t dot = name.find('.');
    if (dot != 5 || !name.starts_with("slot") || name[4] < '1' || name[4] > '0' + states::kSlots) return 0;
    return name.substr(dot) == ".state" || name.substr(dot) == ".png" ? name[4] - '0' : 0;
}

bool drop(const fs::path& path) {
    std::error_code e;
    fs::remove_all(path, e);
    return !e;
}

// `whole`: becomes false when not all of them could be read. A folder that is not there has none.
std::vector<std::string> names_in(const fs::path& folder, bool* whole = nullptr) {
    std::vector<std::string> names;
    std::error_code e;
    for (fs::directory_iterator it(folder, e), end; !e && it != end; it.increment(e)) names.push_back(it->path().filename().string());
    if (whole && e && e != std::errc::no_such_file_or_directory) *whole = false;
    std::sort(names.begin(), names.end());
    return names;
}

int64_t changed(const fs::path& file) {
    struct stat s{};
    return stat(file.string().c_str(), &s) ? 0 : (int64_t)s.st_mtime;
}

void set_time(const fs::path& file, int64_t at) {
    using namespace std::chrono;
    std::error_code e;
    if (at > 0) fs::last_write_time(file, fs::file_time_type::clock::now() + duration_cast<fs::file_time_type::duration>(system_clock::from_time_t((time_t)at) - system_clock::now() + milliseconds(500)), e);
}

bool duplicate(const fs::path& from, const fs::path& to) {
    Bytes contents;
    if (!saves::read_file(from.string(), contents) || !saves::write_file(to.string(), contents)) return false;
    set_time(to, changed(from));
    return true;
}

bool flush(const fs::path& file) {
    FILE* f = fopen(file.string().c_str(), "r+b");
    const bool ok = f && saves::on_device(fileno(f));
    return f && fclose(f) == 0 && ok;
}

bool holds_save(const fs::path& folder, bool* whole = nullptr) {
    const auto names = names_in(folder, whole);
    return std::any_of(names.begin(), names.end(), save_file::is_one);
}

save_file::Look look_at(const fs::path& file) {
    Bytes contents;
    return saves::read_file(file.string(), contents) ? save_file::look(contents) : save_file::Look();
}

// ---- the zip file

struct Closed {
    void operator()(archive* a) const { archive_free(a); }
    void operator()(archive_entry* a) const { archive_entry_free(a); }
};

struct Opened {
    int fd;
    ~Opened() { if (fd >= 0) ::close(fd); }
};

std::string add(archive* zip, const fs::path& file, const std::string& name, bool pack) {
    std::error_code e;
    const uint64_t size = fs::file_size(file, e);
    const Opened in{e ? -1 : ::open(file.string().c_str(), O_RDONLY)};
    if (in.fd < 0) return "backup_unreadable";
    const std::unique_ptr<archive_entry, Closed> entry(archive_entry_new());
    archive_entry_set_pathname_utf8(entry.get(), name.c_str());
    archive_entry_set_size(entry.get(), (la_int64_t)size);
    archive_entry_set_filetype(entry.get(), AE_IFREG);
    archive_entry_set_perm(entry.get(), 0644);
    archive_entry_set_mtime(entry.get(), (time_t)changed(file), 0);
    if (pack) archive_write_zip_set_compression_deflate(zip);
    else archive_write_zip_set_compression_store(zip);
    if (archive_write_header(zip, entry.get()) != ARCHIVE_OK) return "files_not_written";
    std::vector<char> part(kPart);
    uint64_t left = size;
    while (left) {
        const auto n = ::read(in.fd, part.data(), (size_t)std::min<uint64_t>(left, part.size()));
        if (n <= 0) return "backup_unreadable";
        if (archive_write_data(zip, part.data(), (size_t)n) != n) return "files_not_written";
        left -= (uint64_t)n;
    }
    return archive_write_finish_entry(zip) == ARCHIVE_OK ? "" : "files_not_written";
}

// where a file of a backup goes, empty: nowhere
fs::path place(const std::string& name) {
    if (name == g_settings) return incoming() / kSettings;
    if (name.starts_with("states/") && state_slot(name.substr(7))) return incoming() / name;
    if (name.size() > 10 && name.starts_with("save/") && name[9] == '/' && known(name.substr(5, 4)) && of_game(name.substr(10))) return incoming() / name;
    return {};
}

// "": there is room for so much in this folder; else "space <bytes needed> <bytes free> <folder>"
std::string no_room(const fs::path& folder, uint64_t needed) {
    std::error_code e;
    needed += 1 << 20;
    const auto space = fs::space(folder, e);
    return e || space.available >= needed ? "" : "space " + std::to_string(needed) + " " + std::to_string(space.available) + " " + folder.string();
}

uint64_t unzipped(int file) {
    const std::unique_ptr<archive, Closed> zip(archive_read_new());
    archive_read_support_format_zip_seekable(zip.get());
    uint64_t all = 0;
    if (archive_read_open_fd(zip.get(), file, 1 << 16) != ARCHIVE_OK) return 0;
    archive_entry* entry;
    for (int n = 0; n < kMaxEntries && archive_read_next_header(zip.get(), &entry) == ARCHIVE_OK; n++) {
        const char* name = archive_entry_pathname(entry);
        if (name && !place(name).empty() && archive_entry_size(entry) > 0) all += (uint64_t)archive_entry_size(entry);
    }
    return std::min<uint64_t>(all, kAll);
}

std::string unzip(int file, const std::function<bool()>& stopped) {
    if (std::string full = no_room(incoming().parent_path(), unzipped(file)); !full.empty()) return full;
    if (lseek(file, 0, SEEK_SET) != 0) return "backup_damaged";
    const std::unique_ptr<archive, Closed> zip(archive_read_new());
    archive_read_support_format_zip_seekable(zip.get());  // a file that was cut short has no list of its contents
    if (archive_read_open_fd(zip.get(), file, 1 << 16) != ARCHIVE_OK) return "backup_damaged";
    std::set<std::string> names;
    std::vector<uint8_t> part(kPart);
    uint64_t all = 0;
    archive_entry* entry;
    int r;
    while ((r = archive_read_next_header(zip.get(), &entry)) == ARCHIVE_OK) {
        const char* given = archive_entry_pathname_utf8(entry);
        if (!given) given = archive_entry_pathname(entry);
        const std::string name = given ? given : "";
        if (!names.insert(name).second || names.size() > kMaxEntries) return "backup_damaged";
        const fs::path to = archive_entry_filetype(entry) == AE_IFREG ? place(name) : fs::path();
        if (to.empty()) continue;
        std::error_code e;
        fs::create_directories(to.parent_path(), e);
        FILE* out = fopen(to.string().c_str(), "wb");
        bool written = out != nullptr, good = true;
        uint64_t size = 0;
        for (la_ssize_t n; written && good && (n = archive_read_data(zip.get(), part.data(), part.size())) != 0;) {
            good = n > 0 && !(stopped && stopped()) && (size += (uint64_t)n) <= (name.starts_with("states/") ? kState : kSaveFile) && (all += (uint64_t)n) <= kAll;
            if (good) written = fwrite(part.data(), 1, (size_t)n, out) == (size_t)n;
        }
        if (out) written &= fclose(out) == 0;
        if (!good) return "backup_damaged";
        if (!written) return "files_not_written";
        set_time(to, archive_entry_mtime_is_set(entry) ? archive_entry_mtime(entry) : 0);
    }
    return r == ARCHIVE_EOF ? "" : "backup_damaged";
}

// ---- what was found

std::string low(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

bool a_key(const std::string& name) { return low(name).find("key") != std::string::npos; }

std::string take_wii(const Bytes& file, const console::wii_save::Key* key) {
    if (!known(console::wii_save::game_of(file))) return "backup_nothing_files";
    if (!key) return "backup_wii_key";
    console::wii_save::Save save;
    if (!console::wii_save::open(file, *key, save)) return "backup_damaged";
    const fs::path to = incoming() / "save" / save.game;
    std::error_code e;
    fs::create_directories(to, e);
    bool any = false;
    for (const auto& [name, contents] : save.files) {
        if (!save_file::is_one(name)) continue;
        any |= save_file::look(contents).state != save_file::State::Damaged;
        if (!saves::write_file((to / name).string(), contents)) return "files_not_written";
    }
    return any ? "" : "backup_wii_wrong_key";
}

Found look() {
    Found found;
    std::error_code e;
    const fs::path in = incoming();
    // a save of another version of the game works in this one, too
    if (const auto games = names_in(in / "save"); !g_game.empty() && games.size() == 1 && games[0] != g_game) {
        fs::rename(in / "save" / games[0], in / "save" / g_game, e);
        if (!e) found.other = games[0];
    }
    for (const std::string& game : names_in(in / "save")) {
        for (const std::string& name : names_in(in / "save" / game)) {
            if (!save_file::is_one(name)) continue;
            if (const save_file::Look l = look_at(in / "save" / game / name); l.sound) found.parts.save = true;
            else fs::remove(in / "save" / game / name, e), found.damaged.push_back(name[9] - '0' + 1);
        }
        if (!holds_save(in / "save" / game)) drop(in / "save" / game);
    }
    for (int n = 1; n <= states::kSlots; n++)
        if (fs::is_regular_file(in / "states" / states::file_name(n, ".state"), e)) found.slots.push_back(n);
    found.parts.states = !found.slots.empty();
    found.parts.settings = fs::is_regular_file(in / kSettings, e);
    if (!found.parts.any()) found.error = found.damaged.empty() ? "backup_nothing_files" : "backup_damaged";
    return found;
}

Found result(const std::string& error) {
    Found found;
    if (error.empty()) found = look();
    else found.error = error;
    if (!found.error.empty()) forget();
    return found;
}

bool begin() {
    forget();
    std::error_code e;
    return fs::create_directories(incoming(), e) && !e;
}

// ---- the save files from before

// the numbers after "before-" are the time
std::string stamp(int64_t at) {
    const time_t t = (time_t)at;
    struct tm here{};
    localtime_r(&t, &here);
    char out[32];
    strftime(out, sizeof out, "%Y%m%d-%H%M%S", &here);
    return out;
}

bool same(const fs::path& a, const fs::path& b) {
    for (int i = 0; i < save_file::kFiles; i++) {
        const std::string name = "wiimario0" + std::to_string(i);
        Bytes x, y;
        const bool one = saves::read_file((a / name).string(), x), other = saves::read_file((b / name).string(), y);
        std::error_code e, f;
        if (one != other || x != y || (!one && (fs::exists(a / name, e) || fs::exists(b / name, f) || e || f))) return false;
    }
    return true;
}

// The save of a game from before a restore, beside the one in use.
fs::path earlier(const std::string& id, const std::string& game) { return fs::path(g_saves) / (id + "." + game); }

std::vector<std::string> before() {
    std::vector<std::string> all = names_in(g_saves);
    std::erase_if(all, [](const std::string& name) { return !save_file::is_earlier(name) || name.find('.') == name.npos; });
    for (std::string& name : all) name.resize(name.find('.'));
    all.erase(std::unique(all.begin(), all.end()), all.end());
    return all;
}

// The game expects all of its files: those that a restore did not bring stay as they are, or are empty.
bool complete(const fs::path& folder, const fs::path& now) {
    std::error_code e;
    if (!fs::exists(folder / kBanner, e) && fs::exists(now / kBanner, e) && !duplicate(now / kBanner, folder / kBanner)) return false;
    for (int i = 0; i < save_file::kFiles; i++) {
        const std::string name = "wiimario0" + std::to_string(i);
        if (fs::exists(folder / name, e)) continue;
        if (fs::exists(now / name, e) ? !duplicate(now / name, folder / name) : !saves::write_file((folder / name).string(), save_file::unused())) return false;
    }
    return !e && saves::write_folder(folder.string());
}

// ---- a restore: what it changes, and the way back

struct List {
    struct File { std::string name; uint64_t size = 0; bool replaces = false, comes = true; uint64_t sum = 0; };  // replaces: there was one before; !comes: that goes away; sum: of a save file
    std::vector<File> saves, states;  // "R8PE/wiimario00", "slot1.state"
    bool settings = false;
    uint64_t settings_size = 0, settings_now_size = 0;
    std::string before;  // the folder for the save files from before
    std::set<std::string> games() const {
        std::set<std::string> all;
        for (const File& f : saves) all.insert(f.name.substr(0, 4));
        return all;
    }
};

std::string text(const List& l) {
    std::ostringstream out;
    out << "before " << l.before << "\n";
    for (const auto& f : l.saves) out << "save " << f.name << " " << f.size << " " << f.replaces << " " << f.sum << "\n";
    for (const auto& f : l.states) out << (f.comes ? "state " : "gone ") << f.name << " " << f.size << " " << f.replaces << "\n";
    if (l.settings) out << "settings " << l.settings_size << " " << l.settings_now_size << "\n";
    out << "end\n";
    return out.str();
}

bool parse(const Bytes& from, List& l) {
    std::istringstream in(std::string(from.begin(), from.end()));
    for (std::string word; in >> word;) {
        List::File f;
        if (word == "end") return true;
        if (word == "before") {
            if (!(in >> l.before) || !save_file::is_earlier(l.before)) return false;
        } else if (word == "settings") {
            l.settings = true;
            if (!(in >> l.settings_size >> l.settings_now_size)) return false;
        } else if (!(in >> f.name >> f.size >> f.replaces)) return false;
        else if (word == "save" && f.name.size() > 5 && f.name[4] == '/' && known(f.name.substr(0, 4)) && of_game(f.name.substr(5)) && in >> f.sum) l.saves.push_back(f);
        else if ((word == "state" || word == "gone") && state_slot(f.name)) f.comes = word == "state", l.states.push_back(f);
        else return false;
    }
    return false;
}

// Without its list, which the device has lost: what can be seen of it.
List seen(const fs::path& in) {
    List l;
    std::error_code e;
    for (int n = 1; n <= states::kSlots; n++)
        for (const auto& [kind, before] : {std::pair{states::kState, states::kStateBefore}, {states::kPicture, states::kPictureBefore}})
            if (fs::exists(fs::path(g_states) / states::file_name(n, before), e)) l.states.push_back({states::file_name(n, kind)});
    l.settings_now_size = fs::file_size(in / kSettingsNow, e);
    l.settings = !e && l.settings_now_size;
    return l;
}

struct Item {
    fs::path now, next, before;
    bool replaces = false, comes = true;
    fs::path aside, placed;  // of a save: files that are there when `before` is whole, and when `now` is the restored one
};

Item state_item(const List::File& f) {
    const int slot = state_slot(f.name);
    const bool state = f.name.ends_with(states::kState);
    const fs::path at = g_states;
    return {at / f.name, at / states::file_name(slot, state ? states::kNewState : states::kNewPicture), at / states::file_name(slot, state ? states::kStateBefore : states::kPictureBefore), f.replaces, f.comes};
}

std::vector<Item> state_items(const List& l) {
    std::vector<Item> all;
    for (const auto& f : l.states) all.push_back(state_item(f));
    return all;
}

std::vector<Item> save_items(const List& l, const fs::path& in) {
    std::vector<Item> all;
    for (const std::string& game : l.games()) {
        const bool replaces = std::any_of(l.saves.begin(), l.saves.end(), [&](const auto& f) { return f.replaces && f.name.starts_with(game); });
        all.push_back({fs::path(g_saves) / game, in / "save" / game, earlier(l.before, game), replaces, true, in / "save" / (game + ".aside"), in / "save" / (game + ".placed")});
    }
    return all;
}

std::string free_name() {
    const auto taken = before();
    const std::string name = kBefore + stamp(time(nullptr));
    std::string free = name;
    for (int i = 2; std::ranges::find(taken, free) != taken.end(); i++) free = name + "-" + std::to_string(i);
    return free;
}

// The files of a save, not its folder: a drive without a journal (FAT) may have a folder in two places, or in none, after a power cut.
bool copy_save(const fs::path& from, const fs::path& to) {
    std::error_code e;
    bool whole = true;
    if (fs::create_directories(to, e) && !saves::write_folder(to.parent_path().string())) return false;
    for (const std::string& name : names_in(from, &whole)) {
        if (!of_game(name)) continue;
        Bytes contents, there;
        if (!saves::read_file((from / name).string(), contents)) return false;
        if (!(saves::read_file((to / name).string(), there) && there == contents) && !duplicate(from / name, to / name)) return false;
    }
    return whole && !e;
}

bool move(const fs::path& from, const fs::path& to) { return saves::rename_for_good(from.string(), to.string()); }

// It waits at `next`, or it is in use: then what was there is at `before`. Neither: something else has taken it away.
enum class At { Waits, InUse, Lost, Unknown };
At at(const Item& i) {
    std::error_code e;
    const bool waits = fs::exists(i.next, e);
    if (!i.placed.empty()) return !e && fs::exists(i.placed, e) ? At::InUse : e ? At::Unknown : waits ? At::Waits : At::Lost;
    const bool before = !e && fs::exists(i.before, e), now = !e && fs::exists(i.now, e);
    return e ? At::Unknown : waits ? At::Waits : before || (now && !i.replaces) ? At::InUse : At::Lost;
}

// Of a save state. Both can be cut short after any step and called again.
bool forward(const Item& i) {
    std::error_code e;
    if (const At is = at(i); i.comes && is != At::Waits) return is == At::InUse;
    const bool now = fs::exists(i.now, e), before = !e && fs::exists(i.before, e);
    if (e || (now && !before && !move(i.now, i.before))) return false;
    return !i.comes || move(i.next, i.now);
}

// The player has gone on since: a save state of another size is in its place.
bool played_state(const List& l, const Item& i) {
    std::error_code e;
    const auto f = std::find_if(l.states.begin(), l.states.end(), [&](const auto& s) { return s.name == i.now.filename(); });
    const uint64_t size = fs::file_size(i.now, e);
    return !e && size && f != l.states.end() && f->size && size != f->size;
}

bool back(const List& l, const Item& i) {
    std::error_code e;
    const bool in_use = i.comes && at(i) == At::InUse, before = !e && fs::exists(i.before, e), now = !e && fs::exists(i.now, e);
    if (e) return false;
    if (in_use && now && (played_state(l, i) || !move(i.now, i.next))) return played_state(l, i);
    return !before || move(i.before, i.now);
}

// The game has written the save since: a file is neither the restored one nor the one from before. That one becomes one of the earlier saves.
bool keep_played(const List& l, const Item& i) {
    const std::string game = i.now.filename().string();
    for (int n = 0; n < save_file::kFiles; n++) {
        const std::string name = "wiimario0" + std::to_string(n);
        std::error_code e;
        Bytes contents, before;
        if (!fs::exists(i.now / name, e) && !e) continue;
        if (!saves::read_file((i.now / name).string(), contents)) return false;
        const auto f = std::find_if(l.saves.begin(), l.saves.end(), [&](const auto& s) { return s.name == game + "/" + name; });
        const bool ours = (f != l.saves.end() && gx::hash64(contents.data(), contents.size()) == f->sum) || contents == save_file::unused();
        if (!ours && !(saves::read_file((i.before / name).string(), before) && contents == before)) return copy_save(i.now, earlier(free_name(), game));
    }
    return true;
}

// Of a save. Both can be cut short after any step and called again.
bool bring(const List& l, const Item& i) {
    std::error_code e;
    if (const At is = at(i); is != At::Waits) return is == At::InUse;
    if (fs::exists(i.aside, e) ? !keep_played(l, i) : e || (i.replaces && !(drop(i.before) && copy_save(i.now, i.before))) || !saves::write_file(i.aside.string(), {})) return false;
    return copy_save(i.next, i.now) && saves::write_file(i.placed.string(), {});
}

bool take_back(const List& l, const Item& i) {
    std::error_code e;
    if (!fs::exists(i.aside, e)) return !e && drop(i.before);  // nothing has changed yet
    if (!keep_played(l, i)) return false;
    if (!i.replaces) {
        if (!drop(i.now)) return false;
    } else if (fs::exists(i.before, e)) {
        bool whole = true;
        if (!copy_save(i.before, i.now)) return false;
        for (const std::string& name : names_in(i.now, &whole))
            if (of_game(name) && !fs::exists(i.before / name, e) && !e) fs::remove(i.now / name, e);
        if (!whole || e || !saves::write_folder(i.now.string())) return false;
    }
    for (const fs::path& mark : {i.placed, i.aside})
        if (fs::remove(mark, e); e || !saves::write_folder(mark.parent_path().string())) return false;
    return !e && drop(i.before);
}

bool take_settings(const fs::path& file, uint64_t size) {
    std::error_code e;
    return fs::file_size(file, e) == size && !e && g_take && g_take(file.string());
}

// All that the restore in this folder has changed is put back. true: nothing of it is in use.
bool undo(const fs::path& in, List& l) {
    std::error_code e;
    if (!fs::exists(in / kList, e)) return !e;  // it has changed nothing
    Bytes list;
    if (!saves::read_file((in / kList).string(), list)) return false;
    if (!parse(list, l)) l = seen(in);
    bool ok = true;
    for (const Item& i : save_items(l, in)) ok &= take_back(l, i);
    for (const Item& i : state_items(l)) ok &= back(l, i);
    if (fs::file_size(in / kSettingsNow, e) == l.settings_now_size && !e && l.settings) ok &= take_settings(in / kSettingsNow, l.settings_now_size);
    return ok && (l.states.empty() || saves::write_folder(g_states)) && saves::write_folder(g_saves);
}

// Its end, either way: without its list it is none any more. false: the list is still there, and all that belongs to it stays, too.
bool end(const fs::path& in, const List& l) {
    std::error_code e;
    fs::path rest = in;
    if (drop(done()) && saves::rename_for_good(in.string(), done().string())) rest = done();
    else if (fs::remove(in / kList, e); e || !saves::write_folder(in.string())) return false;
    if (!saves::write_folder(g_saves)) return false;
    for (const Item& i : state_items(l)) fs::remove(i.next, e), fs::remove(i.before, e);
    drop(rest);
    return true;
}

bool g_settled = false;  // a restore without a save has ended in this run of the program, but its list is still there

// All of it was in use, and only its list stayed: there is nothing to go back to any more.
bool ended(const List& l, const fs::path& in) {
    const auto saves = save_items(l, in), states = state_items(l);
    if (saves.empty()) return g_settled;
    return std::all_of(saves.begin(), saves.end(), [](const Item& i) { return at(i) == At::InUse; }) &&
           std::none_of(states.begin(), states.end(), [](const Item& i) { return at(i) == At::Waits || at(i) == At::Unknown; });
}

bool give_up() {
    List l;
    std::error_code e;
    if (!fs::exists(incoming(), e)) return !e;
    if (undo(incoming(), l) && end(incoming(), l)) return true;
    LOG("[backup] a restore could not be undone");
    return false;
}

// Before another restore.
bool clear_ready() {
    List l;
    Bytes list;
    const bool in_place = saves::read_file((ready() / kList).string(), list) && parse(list, l) && ended(l, ready());
    if ((!in_place && !undo(ready(), l)) || !end(ready(), l)) return false;
    g_settled = false;
    return true;
}

const char* not_written(bool all_back) { return all_back ? "files_not_written" : "restore_not_ended"; }

bool withdraw() { return give_up() && saves::rename_for_good(ready().string(), incoming().string()) && give_up(); }

void clean_states() {
    std::error_code e;
    for (const std::string& name : names_in(g_states))
        if (states::is_unfinished(name)) fs::remove(fs::path(g_states) / name, e);
}

// What waits against its list: a power cut may have taken the contents of a file, or all of it.
std::string check(const List& l) {
    std::error_code e;
    std::map<std::string, bool> sound;
    for (const auto& f : l.saves) {
        const std::string game = f.name.substr(0, 4);
        const bool waits = fs::exists(ready() / "save" / game, e);
        if (e) return "backup_not_placed";
        if (!waits) continue;
        Bytes contents;
        const fs::path file = ready() / "save" / f.name;
        if (!saves::read_file(file.string(), contents)) return fs::exists(file, e) || e ? "backup_not_placed" : "backup_not_whole";
        const bool save = save_file::is_one(f.name.substr(5));
        if (contents.size() != f.size || (save && !save_file::look(contents).sound)) return "backup_not_whole";
        sound[game] |= save;
    }
    for (const auto& items : {save_items(l, ready()), state_items(l)})
        for (const Item& i : items)
            if (const At is = at(i); i.comes && (is == At::Lost || is == At::Unknown)) return is == At::Lost ? "backup_not_whole" : "backup_not_placed";
    for (const auto& f : l.states)
        if (const Item i = state_item(f); f.comes && at(i) == At::Waits && (fs::file_size(i.next, e) != f.size || e)) return "backup_not_whole";
    if (l.settings && (fs::file_size(ready() / kSettings, e) != l.settings_size || e)) return "backup_not_whole";
    return std::all_of(sound.begin(), sound.end(), [](const auto& g) { return g.second; }) ? "" : "backup_not_whole";
}

bool states_written() {
    for (const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(kTime); states::working(); std::this_thread::sleep_for(std::chrono::milliseconds(20)))
        if (std::chrono::steady_clock::now() > until) return false;
    return true;
}

}  // namespace

void use(const std::string& saves, const std::string& states, const std::string& settings, std::function<bool(const std::string&)> take) {
    g_saves = saves, g_states = states, g_settings = settings, g_take = std::move(take);
}
void play(const std::string& game) { g_game = game; }
const std::string& playing() { return g_game; }

bool keep_save() {
    const fs::path now = fs::path(g_saves) / g_game;
    std::error_code e;
    if (!fs::exists(now, e)) return !e;
    bool read = true;
    if (!holds_save(now, &read)) return read;
    for (const std::string& other : before())
        if (same(earlier(other, g_game), now)) return true;
    const fs::path to = earlier(free_name(), g_game);
    if (copy_save(now, to) && saves::write_folder(to.string()) && saves::write_folder(g_saves)) return true;
    drop(to);
    return false;
}

Parts there() {
    // what cannot be looked at counts as well: write() tells the player
    const auto out_of_reach = [](const fs::path& folder) {
        std::error_code e;
        bool read = true;
        names_in(folder, &read);
        return !read || !fs::is_directory(folder, e);
    };
    Parts p{out_of_reach(g_saves), out_of_reach(g_states)};
    for (const char* game : kGames) {
        bool read = true;
        p.save |= holds_save(fs::path(g_saves) / game, &read) || !read;
    }
    std::error_code e;
    for (int n = 1; n <= states::kSlots; n++) p.states |= fs::is_regular_file(fs::path(g_states) / states::file_name(n, ".state"), e);
    return p;
}

uint64_t states_size() {
    uint64_t all = 0;
    for (const std::string& name : names_in(g_states)) {
        std::error_code e;
        const uint64_t size = state_slot(name) ? fs::file_size(fs::path(g_states) / name, e) : 0;
        if (!e) all += size;
    }
    return all;
}

std::string write(int file, const Parts& parts, const std::string& settings) {
    if (!parts.any()) return "files_not_written";  // an empty backup would look like a good one
    states_written();
    const std::unique_ptr<archive, Closed> zip(archive_write_new());
    archive_write_set_format_zip(zip.get());
    if (archive_write_open_fd(zip.get(), file) != ARCHIVE_OK) return "files_not_written";
    std::string error;
    const auto take = [&](const fs::path& from, const std::string& name, bool pack) {
        if (error.empty()) error = add(zip.get(), from, name, pack);
    };
    bool read = true, save = !parts.save, state = !parts.states;
    if (parts.save)
        for (const char* game : kGames)
            for (const std::string& name : names_in(fs::path(g_saves) / game, &read)) {
                const fs::path from = fs::path(g_saves) / game / name;
                if (!of_game(name)) continue;
                take(from, "save/" + std::string(game) + "/" + name, true);
                save |= save_file::is_one(name) && look_at(from).sound;
            }
    if (parts.states)
        for (const std::string& name : names_in(g_states, &read)) {
            if (!state_slot(name)) continue;
            take(fs::path(g_states) / name, "states/" + name, false);
            state |= name.ends_with(".state");
        }
    if (error.empty() && !(read && save && state)) error = "backup_unreadable";
    if (parts.settings) take(settings, g_settings, true);
    if (!error.empty()) LOG("[backup] %s: %s", error.c_str(), archive_error_string(zip.get()) ? archive_error_string(zip.get()) : "a file or a folder");
    const bool written = archive_write_close(zip.get()) == ARCHIVE_OK && saves::on_device(file);
    return !error.empty() ? error : written ? "" : "files_not_written";
}

std::string write_to(const std::string& file, const Parts& parts, const std::string& settings, const std::string& note) {
    const std::string part = file + ".new";
    saves::write_file(note, Bytes(part.begin(), part.end()));  // without space for it there is a backup all the same
    FILE* f = fopen(part.c_str(), "wb");
    std::string error = f ? write(fileno(f), parts, settings) : "files_not_written";
    if (!saves::put_in_place(f, error.empty(), part, file) && error.empty()) error = "files_not_written";
    std::error_code e;
    if (!fs::exists(part, e) && !e) fs::remove(note, e);
    return error;
}

void remove_unfinished(const std::string& note) {
    Bytes part;
    std::error_code e;
    if (!saves::read_file(note, part)) return;
    const fs::path file = std::string(part.begin(), part.end());
    if (file.extension() == ".new") fs::remove(file, e);
    if (!e && fs::exists(file.parent_path(), e)) fs::remove(note, e);  // else its drive is not there
}

bool has_room([[maybe_unused]] int file, [[maybe_unused]] uint64_t size) {
#ifndef _WIN32
    struct stat now{};
    struct statvfs drive{};
    if (fstat(file, &now) == 0 && fstatvfs(file, &drive) == 0 && drive.f_blocks) return (uint64_t)drive.f_bavail * drive.f_frsize + (uint64_t)now.st_size >= size;
#endif
    return true;
}

bool copy_over(int whole, int file) {
    std::vector<uint8_t> part(kPart);
    for (;;) {
        const auto n = ::read(whole, part.data(), (unsigned)part.size());
        if (n < 0) return false;
        if (!n) return saves::on_device(file);
        for (ssize_t done = 0; done < n;) {
            const auto w = ::write(file, part.data() + done, (unsigned)(n - done));
            if (w <= 0) return false;
            done += w;
        }
    }
}

// `all`: every file could be read. One that could not is an empty file by now.
static Found told(bool all, const std::vector<std::string>& unread = {}) {
    Found found = result("");
    if (!all && found.error == "backup_damaged") found.error = "restore_unreadable";
    found.unread = unread;
    return found;
}

std::string Found::left_out() const {
    std::string s;
    const auto add = [&](const std::string& one) { s += (s.empty() ? "" : ", ") + one; };
    if (error.empty()) for (const int n : damaged) add(std::to_string(n));
    for (const std::string& name : unread) add(name);
    return s;
}

Found read(const std::vector<File>& files, const Stopped& stopped) {
    if (!begin()) return result("files_not_written");
    std::error_code e;
    console::wii_save::Key key;
    bool has_key = false, all = true;
    std::vector<Bytes> wii;
    std::vector<std::string> unread;
    for (const File& f : files) {
        const std::string name = low(f.name);
        const bool zip = name.ends_with(".zip"), state = state_slot(name) != 0;
        const uint64_t most = zip ? kAll : state ? kState : kSaveFile;
        if (!zip && !state && !of_game(name) && !name.ends_with(".bin") && !a_key(name)) continue;
        struct stat now{};
        if (zip && f.fd >= 0 && fstat(f.fd, &now) == 0 && S_ISREG(now.st_mode) && lseek(f.fd, 0, SEEK_SET) == 0) {  // else it comes from an app that can only hand it over from its start to its end
            if ((uint64_t)now.st_size > most) return result("backup_damaged");
            if (const std::string error = unzip(f.fd, stopped); !error.empty()) return result(error);
            continue;
        }
        const fs::path to = zip ? incoming() / "backup.zip" : state ? incoming() / "states" / name : incoming() / "file";
        fs::create_directories(to.parent_path(), e);
        FILE* out = fopen(to.string().c_str(), "wb");
        if (!out) return result("files_not_written");
        std::vector<uint8_t> part(kPart);
        uint64_t size = 0;
        ssize_t n = f.fd < 0 ? -1 : 0;  // Windows ends a program that reads from -1
        bool written = true;
        while (n >= 0 && !(stopped && stopped()) && (n = ::read(f.fd, part.data(), (unsigned)part.size())) > 0 && (size += (uint64_t)n) <= most && written) written = fwrite(part.data(), 1, (size_t)n, out) == (size_t)n;
        written &= fclose(out) == 0;
        if (!written) return result("files_not_written");
        if (size > most && !zip && !state && !of_game(name)) {  // no key and no data.bin
            drop(to);
            continue;
        }
        if (size > most) return result("backup_damaged");
        if (!save_file::is_one(name) && (n < 0 || !size)) {  // an empty one stands for it in what Android copies
            drop(to), unread.push_back(f.name);
            continue;
        }
        if (n < 0) all = false, fs::resize_file(to, 0, e);  // look() finds it damaged
        if (zip) {
            const std::string error = [&] {
                const Opened in{::open(to.string().c_str(), O_RDONLY)};
                return in.fd < 0 ? "backup_damaged" : unzip(in.fd, stopped);
            }();
            drop(to);
            if (!error.empty()) return result(error);
            continue;
        }
        if (state) continue;
        Bytes contents;
        if (!saves::read_file(to.string(), contents)) return result("backup_damaged");
        drop(to);
        if (of_game(name)) {
            const fs::path at = incoming() / "save" / (g_game.empty() ? kGames[0] : g_game);
            fs::create_directories(at, e);
            if (!saves::write_file((at / name).string(), contents)) return result("files_not_written");
        } else if (!console::wii_save::game_of(contents).empty()) wii.push_back(std::move(contents));
        else has_key |= a_key(name) && console::wii_save::read_key(contents, key);
    }
    for (const Bytes& f : wii)
        if (const std::string error = take_wii(f, has_key ? &key : nullptr); !error.empty()) {
            Found found = result(error);
            found.unread = unread;
            return found;
        }
    return told(all, unread);
}

Found read_folder(const std::string& folder, const Stopped& stopped) {
    if (!begin()) return result("files_not_written");
    // a console names the folder by the game's letters as numbers: title/00010000/52385045/data
    const auto game_of = [](const fs::path& at) -> std::string {
        for (fs::path p = at; p.has_relative_path(); p = p.parent_path()) {
            const std::string name = low(p.filename().string());
            for (const char* game : kGames) {
                char number[16];
                snprintf(number, sizeof number, "%02x%02x%02x%02x", game[0], game[1], game[2], game[3]);
                if (name == number || name == low(game)) return game;
            }
        }
        return "";
    };
    struct Place { std::string game; int64_t saved = 0; fs::path at; };
    std::vector<Place> places;
    std::vector<fs::path> wii, open = {fs::path(folder)};
    std::error_code e;
    std::vector<std::string> closed;  // folders that can't be read
    for (int seen = 0; !open.empty() && seen < kMaxFolders && !(stopped && stopped()); seen++) {
        const fs::path at = open.front();
        open.erase(open.begin());
        if (at.lexically_normal() == fs::path(g_saves).lexically_normal()) continue;
        Place place{game_of(at), 0, at};
        bool good = true;
        for (const std::string& name : names_in(at, &good)) {
            if (fs::is_directory(fs::symlink_status(at / name, e))) open.push_back(at / name);
            else if (save_file::is_one(low(name))) place.saved = std::max(place.saved, changed(at / name));
            else if (low(name) == "data.bin") wii.push_back(at);
        }
        if (place.saved) places.push_back(place);
        if (!good) closed.push_back(at.filename().string() + "/");
    }
    // the one for this game, then the one that was played last
    std::sort(places.begin(), places.end(), [](const Place& a, const Place& b) { return std::pair(a.game == g_game, a.saved) > std::pair(b.game == g_game, b.saved); });
    if (!places.empty()) {
        const fs::path to = incoming() / "save" / (places[0].game.empty() ? g_game.empty() ? kGames[0] : g_game : places[0].game);
        fs::create_directories(to, e);
        bool read = true, all = true;
        for (const std::string& name : names_in(places[0].at, &read)) {
            if (!of_game(low(name))) continue;
            Bytes contents;
            if (!saves::read_file((places[0].at / name).string(), contents) || contents.empty()) {
                if (!save_file::is_one(low(name))) continue;
                all = false, contents.clear();  // look() finds it damaged
            }
            if (!saves::write_file((to / low(name)).string(), contents)) return result("files_not_written");
            set_time(to / low(name), changed(places[0].at / name));
        }
        return read ? told(all, closed) : result("restore_unreadable");
    }
    std::string error = closed.empty() ? "backup_nothing_folder" : "backup_nothing_read";
    std::set<std::string> unread;
    for (const fs::path& at : wii) {
        std::vector<File> files;
        for (const std::string& name : names_in(at))
            if (low(name) == "data.bin" || a_key(name)) files.push_back({name, ::open((at / name).string().c_str(), O_RDONLY)});
        const Found found = read(files);
        for (const File& f : files) if (f.fd >= 0) ::close(f.fd);
        if (found.error.empty()) return found;
        if (found.error != "backup_nothing_files") error = found.error;
        unread.insert(found.unread.begin(), found.unread.end());
    }
    if (!unread.empty() && error == "backup_nothing_folder") error = "backup_nothing_read";
    Found found = result(error);
    found.unread.assign(unread.begin(), unread.end());
    return found;
}

Found read_kept(const std::string& id) {
    const auto all = kept();
    const auto it = std::find_if(all.begin(), all.end(), [&](const Kept& k) { return k.id == id; });
    if (it == all.end()) return result("restore_unreadable");
    if (!begin()) return result("files_not_written");
    const fs::path to = incoming() / "save" / g_game;
    std::error_code e;
    fs::create_directories(to, e);
    if (!it->whole) return duplicate(fs::path(g_saves) / g_game / kHistory / id, to / id.substr(0, id.find('.'))) ? result("") : result("files_not_written");
    bool read = true;
    for (const std::string& name : names_in(earlier(id, g_game), &read))
        if (of_game(name) && !duplicate(earlier(id, g_game) / name, to / name)) return result("files_not_written");
    return result(read ? "" : "restore_unreadable");
}

std::string restore(const Parts& parts, const std::string& settings, std::vector<std::string>& refused) {
    std::error_code e;
    const fs::path in = incoming();
    // a save state that is still written uses the same names
    if (!states_written() || (fs::exists(ready(), e) && !clear_ready())) return forget(), "files_not_written";
    List l;
    l.before = free_name();
    const auto failed = [&](const std::string& full = "") -> std::string {
        for (const Item& i : state_items(l)) fs::remove(i.next, e);
        const std::string why = not_written(give_up());
        return full.empty() || why != "files_not_written" ? why : full;
    };
    if (parts.states) {
        fs::create_directories(g_states, e);
        uint64_t all = 0;
        for (const std::string& name : names_in(in / "states"))
            if (const auto size = fs::file_size(in / "states" / name, e); !e) all += size;
        for (const int n : look().slots) {
            const fs::path state = in / "states" / states::file_name(n, states::kState), picture = in / "states" / states::file_name(n, states::kPicture);
            if (const std::string why = states::why_not(state.string()); !why.empty()) {
                if (std::find(refused.begin(), refused.end(), why) == refused.end()) refused.push_back(why);
                continue;
            }
            for (const fs::path& from : {state, picture}) {
                l.states.push_back({from.filename().string(), 0, false, fs::exists(from, e)});
                const Item i = state_item(l.states.back());
                l.states.back().replaces = fs::exists(i.now, e);
                fs::remove(i.before, e), fs::remove(i.next, e);
                if (!i.comes) continue;
                fs::rename(from, i.next, e);
                if (e) {  // the folder for the states may be on another drive
                    if (std::string full = no_room(g_states, all); !full.empty()) return failed(full);
                    if (!fs::copy_file(from, i.next, e)) return failed();
                    all -= std::min<uint64_t>(all, fs::file_size(i.next, e));
                }
                if (!flush(i.next)) return failed();
                l.states.back().size = fs::file_size(i.next, e);
            }
        }
        if (!saves::write_folder(g_states)) return failed();
    }
    drop(in / "states");
    if (parts.save) {
        bool good = true;
        for (const std::string& game : names_in(in / "save", &good)) {
            const bool there = fs::exists(fs::path(g_saves) / game, e);
            for (const std::string& name : names_in(in / "save" / game, &good)) {
                Bytes contents;
                good = good && saves::read_file((in / "save" / game / name).string(), contents) && flush(in / "save" / game / name);
                l.saves.push_back({game + "/" + name, contents.size(), there, true, gx::hash64(contents.data(), contents.size())});
            }
            good = good && saves::write_folder((in / "save" / game).string());
        }
        if (!good) return failed();
    } else drop(in / "save");
    if (parts.settings) {
        l.settings = true;
        if (!duplicate(settings, in / kSettingsNow) || !flush(in / kSettings)) return failed();
        l.settings_size = fs::file_size(in / kSettings, e), l.settings_now_size = fs::file_size(in / kSettingsNow, e);
        if (e) return failed();
    } else drop(in / kSettings);
    const std::string list = text(l);
    return saves::write_file((in / kList).string(), Bytes(list.begin(), list.end())) ? "" : failed();
}

std::string settle() {
    List l;
    Bytes list;
    std::error_code e;
    if (!saves::read_file((incoming() / kList).string(), list) || !parse(list, l)) return not_written(give_up());
    if (!saves::rename_for_good(incoming().string(), ready().string())) return not_written(fs::exists(ready(), e) ? withdraw() : !e && give_up());
    const auto states = state_items(l);
    const bool good = check(l).empty() && std::all_of(states.begin(), states.end(), forward) && (states.empty() || saves::write_folder(g_states)) &&
                      (!l.settings || take_settings(ready() / kSettings, l.settings_size));
    if (!good) return not_written(withdraw());
    g_settled = l.saves.empty();  // else the next start may still have to put it back
    if (g_settled && end(ready(), l)) g_settled = false;
    return "";
}

void forget() { give_up(); }

std::vector<Kept> kept() {
    std::vector<Kept> all;
    if (g_game.empty()) return all;
    for (const std::string& name : before()) {
        Kept k{name, 0, true, {}};
        for (int i = 0; i < save_file::kFiles; i++) {
            const fs::path file = earlier(name, g_game) / ("wiimario0" + std::to_string(i));
            const save_file::Look look = look_at(file);
            if (look.state != save_file::State::Used) continue;
            k.files.push_back({i + 1, look});
            k.saved = std::max(k.saved, changed(file));
        }
        if (!k.files.empty()) all.push_back(k);
    }
    const fs::path now = fs::path(g_saves) / g_game;
    for (const std::string& name : names_in(now / kHistory)) {
        const std::string of = name.substr(0, name.find('.'));
        Bytes contents, current;
        if (!save_file::is_one(of) || name.ends_with(".new") || !saves::read_file((now / kHistory / name).string(), contents)) continue;
        const save_file::Look look = save_file::look(contents);
        saves::read_file((now / of).string(), current);
        if (look.state == save_file::State::Used && contents != current) all.push_back({name, changed(now / kHistory / name), false, {{of[9] - '0' + 1, look}}});
    }
    std::stable_sort(all.begin(), all.end(), [](const Kept& a, const Kept& b) { return a.saved > b.saved; });
    return all;
}

int free_file() {
    if (g_game.empty()) return 0;
    std::error_code e;
    for (int i = 0; i < save_file::kFiles; i++) {
        const fs::path file = fs::path(g_saves) / g_game / ("wiimario0" + std::to_string(i));
        if (look_at(file).state == save_file::State::Unused || (!fs::exists(file, e) && !e)) return i + 1;
    }
    return 0;
}

std::string finish() {
    std::error_code e;
    drop(done());
    if (!give_up()) return "restore_not_ended";
    const bool waits = fs::exists(ready(), e), listed = waits && !e && fs::exists(ready() / kList, e);
    if (e) return "backup_not_placed";
    const bool lost = waits && !listed && !names_in(ready() / "save").empty();
    if (!listed) {
        if (waits) drop(ready());
        clean_states();
        return lost ? "backup_not_whole" : "";
    }
    List l;
    Bytes list;
    std::string why = !saves::read_file((ready() / kList).string(), list) ? "backup_not_placed" : !parse(list, l) ? "backup_not_whole" : "";
    const bool in_place = why.empty() && ended(l, ready());
    if (why.empty() && !in_place) why = check(l);
    const auto saves = save_items(l, ready()), states = state_items(l);
    const auto place = [&] {
        for (const Item& i : saves)
            if (at(i) == At::Waits && !complete(i.next, i.now)) return false;
        if (l.settings && !take_settings(ready() / kSettings, l.settings_size)) return false;  // before the save: once that is in place, so is all
        return std::ranges::all_of(states, forward) && std::ranges::all_of(saves, [&](const Item& i) { return bring(l, i); });
    };
    if (why.empty() && !in_place && !place()) why = "backup_not_placed";
    if (!why.empty() && !withdraw()) why = "restore_not_ended";
    LOG("[backup] what was restored %s", why.empty() ? "is in place" : why.c_str());
    if (why == "restore_not_ended") return why;
    if (why.empty()) {
        if (!end(ready(), l)) return LOG("[backup] its list could not be deleted"), "";  // the next start does it
        for (const Item& i : saves) {
            bool read = true, spare = !holds_save(i.before, &read) && read;
            for (const std::string& other : before()) spare |= other != l.before && same(earlier(other, i.now.filename().string()), i.before);
            if (spare) drop(i.before);
        }
    }
    clean_states();
    return why;
}

Target target(const std::string& chosen) {
    if (low(chosen).ends_with(".zip")) return {chosen, false};
    std::error_code e;
    const std::string file = chosen + ".zip";
    return {file, fs::exists(file, e) || e};
}

}  // namespace backup
