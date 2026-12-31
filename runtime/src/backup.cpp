#include "backup.h"

#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <sys/stat.h>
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

#include "runtime.h"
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
constexpr const char *kNewState = ".state.new", *kNewPicture = ".new.png";
constexpr int kMaxEntries = 2048, kMaxFolders = 4000, kTime = 15;
constexpr const char *kGames[] = {"R8PE", "R8PP", "R8PJ", "R8PK"}, *kBanner = "banner.bin", *kHistory = "backups", *kBefore = "before-", *kIncoming = "restoring", *kReady = "restored", *kList = "files";

std::string g_saves, g_states, g_settings, g_game;
std::vector<std::pair<int, bool>> g_waiting;  // the save states beside those in use, and whether they have a picture

fs::path incoming() { return fs::path(g_saves) / kIncoming; }
fs::path ready() { return fs::path(g_saves) / kReady; }
bool known(const std::string& game) { return std::find(std::begin(kGames), std::end(kGames), game) != std::end(kGames); }
bool of_game(const std::string& name) { return save_file::is_one(name) || name == kBanner; }
int state_slot(const std::string& name) {
    const size_t dot = name.find('.');
    if (dot != 5 || !name.starts_with("slot") || name[4] < '1' || name[4] > '0' + states::kSlots) return 0;
    return name.substr(dot) == ".state" || name.substr(dot) == ".png" ? name[4] - '0' : 0;
}
std::string slot_file(int slot, const char* kind) { return "slot" + std::to_string(slot) + kind; }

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
    if (name == g_settings) return incoming() / "settings";
    if (name.starts_with("states/") && state_slot(name.substr(7))) return incoming() / name;
    if (name.size() > 10 && name.starts_with("save/") && name[9] == '/' && known(name.substr(5, 4)) && of_game(name.substr(10))) return incoming() / name;
    return {};
}

std::string unzip(const fs::path& file) {
    const std::unique_ptr<archive, Closed> zip(archive_read_new());
    archive_read_support_format_zip_seekable(zip.get());  // a file that was cut short has no list of its contents
    const Opened in{::open(file.string().c_str(), O_RDONLY)};
    if (in.fd < 0 || archive_read_open_fd(zip.get(), in.fd, 1 << 16) != ARCHIVE_OK) return "backup_damaged";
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
            good = n > 0 && (size += (uint64_t)n) <= (name.starts_with("states/") ? kState : kSaveFile) && (all += (uint64_t)n) <= kAll;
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
        if (fs::is_regular_file(in / "states" / slot_file(n, ".state"), e)) found.slots.push_back(n);
    found.parts.states = !found.slots.empty();
    found.parts.settings = fs::is_regular_file(in / "settings", e);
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

std::vector<std::string> before() {
    std::vector<std::string> all = names_in(g_saves);
    std::erase_if(all, [](const std::string& name) { return !save_file::is_earlier(name); });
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

// The waiting files against the list of restore(): a power cut may have taken the contents of one, or all of it.
std::string check(const std::string& game) {
    const auto lost = [](const fs::path& file) {
        std::error_code e;
        return fs::exists(file, e) || e ? "backup_not_placed" : "backup_not_whole";
    };
    Bytes list;
    if (!saves::read_file((ready() / kList).string(), list)) return lost(ready() / kList);
    std::istringstream lines(std::string(list.begin(), list.end()));
    std::string name;
    bool any = false;
    for (size_t size; lines >> name >> size;) {
        if (!name.starts_with(game + "/")) continue;
        Bytes contents;
        if (!saves::read_file((ready() / name).string(), contents)) return lost(ready() / name);
        const bool save = save_file::is_one(name.substr(game.size() + 1));
        if (contents.size() != size || (save && !save_file::look(contents).sound)) return "backup_not_whole";
        any |= save;
    }
    return any ? "" : "backup_not_whole";
}

// At any moment there is a whole save, at its place or in the folder that waits, and the one before as well.
bool put(const std::string& game) {
    const fs::path from = ready() / game, now = fs::path(g_saves) / game;
    std::error_code e, back;
    if (!complete(from, now)) return false;
    if (fs::exists(now / kHistory, e) && !fs::exists(from / kHistory, e)) fs::rename(now / kHistory, from / kHistory, e);
    const auto undo = [&] {
        fs::create_directories(now, back);
        if (fs::exists(from / kHistory, back)) fs::rename(from / kHistory, now / kHistory, back);
        drop(from);
        return false;
    };
    if (e) return undo();
    if (fs::exists(now, e)) {
        fs::path aside;
        const std::string name = kBefore + stamp(time(nullptr));
        for (int i = 1; aside.empty() || fs::exists(aside / game, e); i++) aside = fs::path(g_saves) / (i > 1 ? name + "-" + std::to_string(i) : name);
        fs::create_directories(aside, e);
        if (!e) fs::rename(now, aside / game, e);
        if (e) return fs::remove(aside, back), undo();
        saves::write_folder(aside.string()), saves::write_folder(g_saves);
        fs::rename(from, now, e);
        if (e) return fs::rename(aside / game, now, back), fs::remove(aside, back), undo();
        bool read = true, spare = !holds_save(aside / game, &read) && read;
        for (const std::string& other : before()) spare |= fs::path(g_saves) / other != aside && same(fs::path(g_saves) / other / game, aside / game);
        if (spare) drop(aside);
    } else fs::rename(from, now, e);
    if (e) return false;
    return saves::write_folder(g_saves);
}

}  // namespace

void use(const std::string& saves, const std::string& states, const std::string& settings) { g_saves = saves, g_states = states, g_settings = settings; }
void play(const std::string& game) { g_game = game; }
const std::string& playing() { return g_game; }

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
    for (int n = 1; n <= states::kSlots; n++) p.states |= fs::is_regular_file(fs::path(g_states) / slot_file(n, ".state"), e);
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
    for (const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(kTime); states::working() && std::chrono::steady_clock::now() < until;) std::this_thread::sleep_for(std::chrono::milliseconds(20));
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

Found read(const std::vector<File>& files) {
    if (!begin()) return result("files_not_written");
    std::error_code e;
    console::wii_save::Key key;
    bool has_key = false;
    std::vector<Bytes> wii;
    for (const File& f : files) {
        const std::string name = low(f.name);
        const bool zip = name.ends_with(".zip"), state = state_slot(name) != 0;
        const uint64_t most = zip ? kAll : state ? kState : kSaveFile;
        if (!zip && !state && !of_game(name) && !name.ends_with(".bin") && !a_key(name)) continue;
        const fs::path to = zip ? incoming() / "backup.zip" : state ? incoming() / "states" / name : incoming() / "file";
        fs::create_directories(to.parent_path(), e);
        FILE* out = fopen(to.string().c_str(), "wb");
        if (!out) return result("files_not_written");
        std::vector<uint8_t> part(kPart);
        uint64_t size = 0;
        ssize_t n;
        bool written = true;
        while ((n = ::read(f.fd, part.data(), (unsigned)part.size())) > 0 && (size += (uint64_t)n) <= most && written) written = fwrite(part.data(), 1, (size_t)n, out) == (size_t)n;
        written &= fclose(out) == 0;
        if (!written) return result("files_not_written");
        if (n < 0 || size > most) return result("backup_damaged");
        if (zip) {
            const std::string error = unzip(to);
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
        if (const std::string error = take_wii(f, has_key ? &key : nullptr); !error.empty()) return result(error);
    return result("");
}

Found read_folder(const std::string& folder) {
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
    for (int seen = 0; !open.empty() && seen < kMaxFolders; seen++) {
        const fs::path at = open.front();
        open.erase(open.begin());
        if (at.lexically_normal() == fs::path(g_saves).lexically_normal()) continue;
        Place place{game_of(at), 0, at};
        for (const std::string& name : names_in(at)) {
            if (fs::is_directory(fs::symlink_status(at / name, e))) open.push_back(at / name);
            else if (save_file::is_one(low(name))) place.saved = std::max(place.saved, changed(at / name));
            else if (low(name) == "data.bin") wii.push_back(at);
        }
        if (place.saved) places.push_back(place);
    }
    // the one for this game, then the one that was played last
    std::sort(places.begin(), places.end(), [](const Place& a, const Place& b) { return std::pair(a.game == g_game, a.saved) > std::pair(b.game == g_game, b.saved); });
    if (!places.empty()) {
        const fs::path to = incoming() / "save" / (places[0].game.empty() ? g_game.empty() ? kGames[0] : g_game : places[0].game);
        fs::create_directories(to, e);
        bool read = true;
        for (const std::string& name : names_in(places[0].at, &read))
            if (of_game(low(name)) && !duplicate(places[0].at / name, to / low(name))) return result("files_not_written");
        return result(read ? "" : "restore_unreadable");
    }
    std::string error = "backup_nothing_folder";
    for (const fs::path& at : wii) {
        std::vector<File> files;
        for (const std::string& name : names_in(at))
            if (low(name) == "data.bin" || a_key(name)) files.push_back({name, ::open((at / name).string().c_str(), O_RDONLY)});
        const Found found = read(files);
        for (const File& f : files) if (f.fd >= 0) ::close(f.fd);
        if (found.error.empty()) return found;
        if (found.error != "backup_nothing_files") error = found.error;
    }
    return result(error);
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
    for (const std::string& name : names_in(fs::path(g_saves) / id / g_game, &read))
        if (of_game(name) && !duplicate(fs::path(g_saves) / id / g_game / name, to / name)) return result("files_not_written");
    return result(read ? "" : "restore_unreadable");
}

std::string settings_file() { return (incoming() / "settings").string(); }

std::string restore(const Parts& parts, std::vector<std::string>& refused) {
    std::error_code e;
    const auto failed = [] { return settle(false); };
    g_waiting.clear();
    if (parts.states) {
        fs::create_directories(g_states, e);
        for (const int n : look().slots) {
            const fs::path from = incoming() / "states", to = g_states, part = to / slot_file(n, kNewState), picture = to / slot_file(n, kNewPicture);
            if (const std::string why = states::why_not((from / slot_file(n, ".state")).string()); !why.empty()) {
                if (std::find(refused.begin(), refused.end(), why) == refused.end()) refused.push_back(why);
                continue;
            }
            // another folder may be on another drive
            const bool pictured = fs::copy_file(from / slot_file(n, ".png"), picture, fs::copy_options::overwrite_existing, e) && flush(picture);
            g_waiting.emplace_back(n, pictured);
            if (!fs::copy_file(from / slot_file(n, ".state"), part, fs::copy_options::overwrite_existing, e) || !flush(part)) return failed();
        }
    }
    if (parts.save) {
        const fs::path from = incoming() / "save";
        std::string list;
        bool good = true;
        for (const std::string& game : names_in(from, &good)) {
            for (const std::string& name : names_in(from / game, &good)) {
                const uint64_t size = fs::file_size(from / game / name, e);
                good = good && !e && flush(from / game / name);
                list += game + "/" + name + " " + std::to_string(size) + "\n";
            }
            saves::write_folder((from / game).string());
        }
        if (!good || !saves::write_file((from / kList).string(), Bytes(list.begin(), list.end())) || !drop(ready())) return failed();
        fs::rename(from, ready(), e);
        if (e || !saves::write_folder(g_saves)) return failed();
    }
    return "";
}

std::string settle(bool good) {
    std::error_code e;
    for (const auto& [n, pictured] : g_waiting) {
        const fs::path at = g_states, part = at / slot_file(n, kNewState), picture = at / slot_file(n, kNewPicture);
        if (good) good = saves::put_in_place(fopen(part.string().c_str(), "r+b"), true, part.string(), (at / slot_file(n, ".state")).string());
        if (good && pictured) fs::rename(picture, at / slot_file(n, ".png"), e);
        else if (good) fs::remove(at / slot_file(n, ".png"), e);
        else fs::remove(part, e);
        fs::remove(picture, e);
    }
    g_waiting.clear();
    if (!good) drop(ready());
    forget();
    return good ? "" : "files_not_written";
}

void forget() { drop(incoming()); }

std::vector<Kept> kept() {
    std::vector<Kept> all;
    if (g_game.empty()) return all;
    for (const std::string& name : before()) {
        Kept k{name, 0, true, {}};
        for (int i = 0; i < save_file::kFiles; i++) {
            const fs::path file = fs::path(g_saves) / name / g_game / ("wiimario0" + std::to_string(i));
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

std::string finish() {
    forget();
    bool read = true, waits = false;
    std::string error;
    for (const std::string& game : names_in(ready(), &read)) {
        if (!known(game)) continue;
        std::string why = check(game);
        if (why.empty() && !put(game)) why = "backup_not_placed";
        LOG("[backup] the restored save %s", why.empty() ? "is in place" : why.c_str());
        if (!why.empty()) error = why;
        // the only one there is waits for the next start
        std::error_code e;
        if (why == "backup_not_whole" || fs::exists(fs::path(g_saves) / game, e)) drop(ready() / game);
        waits |= fs::exists(ready() / game, e);
    }
    if (!read) return "backup_not_placed";
    if (!waits) drop(ready());
    return error;
}

Target target(const std::string& chosen) {
    if (low(chosen).ends_with(".zip")) return {chosen, false};
    std::error_code e;
    const std::string file = chosen + ".zip";
    return {file, fs::exists(file, e) || e};
}

}  // namespace backup
