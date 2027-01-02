#include "files_menu.h"

#include <fcntl.h>
#include <unistd.h>

#include <ctime>
#include <filesystem>
#include <utility>

#include "../backup.h"
#include "../runtime.h"
#include "chooser.h"
#include "desktop.h"
#include "places.h"
#include "rows.h"

namespace desktop::files_menu {
namespace {

using namespace menu;
using backup::Found;
using backup::Parts;
namespace fs = std::filesystem;

// Files that can belong together, for the list of our own, which has no choice of several: the whole folder is chosen there
const std::vector<std::string> kLoose = {"wiimario00", "wiimario01", "wiimario02", "wiimario03", "data.bin", "state"};
const std::vector<SDL_DialogFileFilter> kZip = {{"SuperPaperFlip .zip", "zip"}}, kAny = {{"*", "*"}};

// as soon as nothing else is asked, also when the menu is closed
void say(std::function<void()> dialog) { is_open() && !g_view.asking() ? dialog() : open_with(std::move(dialog)); }

Errands g_errands({.turn = [] { return g_view.turn(); }, .open = is_open, .asking = [] { return g_view.asking(); },
                   .wait = [](const char* status, const char* button, std::function<void()> pressed) { ask(nullptr, text(status), {{text(button), ui::Button::Cancel}}, [pressed](int) { pressed(); }); },
                   .dismiss = [] { g_view.dismiss(); }, .say = say});

Parts g_parts, g_has;
std::vector<backup::Kept> g_kept;  // as they were when their page was opened

void part(ui::Dialog& d, const std::string& label, bool Parts::*which) {
    if (g_has.*which) d.toggles.push_back({label, g_parts.*which, [which](bool on) { g_parts.*which = on; }});
}

// at least one of them has to be on
void choose_parts(ui::Dialog d, const char* go, std::function<void()> then, std::function<void()> cancelled) {
    d.buttons = {{text("opt_cancel"), ui::Button::Cancel}, {text(go), ui::Button::Main}};
    const ui::Dialog question = d;
    g_view.ask(std::move(d), [=](int i) {
        if (i != 1) return cancelled();
        if (g_parts.any()) return then();
        ui::Dialog again = question;
        for (auto& t : again.toggles) t.on = false;
        choose_parts(std::move(again), go, then, cancelled);
    });
}

void failed(const std::string& error, const std::string& left_out = "") {
    // these are sentences of their own
    const bool whole = error.starts_with("backup_nothing") || error.starts_with("backup_wii");
    const size_t folder = error.starts_with("space ") ? error.find(' ', error.find(' ', 6) + 1) : error.npos;
    if (folder != error.npos) return tell_now(not_opened(error) + "\n" + places::shown(error.substr(folder + 1)), "backup_title");
    tell_now((whole ? text(error) : text("backup_failed", {text(error)})) + (left_out.empty() ? "" : "\n\n" + text("backup_file_damaged", {left_out})), "backup_title");
}

std::string file_name(const Parts& p) {
    char day[32];
    const time_t now = time(nullptr);
    struct tm here{};
    localtime_r(&now, &here);
    strftime(day, sizeof day, "%Y-%m-%d-%H.%M", &here);
    std::string what = p.save + p.states + p.settings > 1 ? "" : text(p.save ? "backup_name_save" : p.states ? "backup_name_states" : "backup_name_settings") + "-";
    for (char& c : what) if (c == ' ') c = '-';
    return "SuperPaperFlip-" + what + day + ".zip";
}

std::string settings_now() { return config::cache_dir + "/settings.txt"; }

std::string write(const std::string& file, const Parts& parts) {
    const std::string settings = settings_now();
    std::error_code e;
    const std::string error = !parts.settings || options::copy_to(settings) ? backup::write_to(file, parts, settings, places::unfinished_backup().string()) : "files_not_written";
    fs::remove(settings, e);
    return error;
}

void write_to(const std::string& file, const Parts& parts) {
    work("backup_exporting", [file, parts]() -> Errands::Outcome {
        const std::string error = write(file, parts);
        return {.now = nullptr, .say = [error, words = text("backup_exported", {places::shown(file)})] { error.empty() ? tell_now(words, "backup_title") : failed(error); }};
    });
}

void choose_file() {
    chooser::save(window(), text("backup_save_file"), kZip, file_name(g_parts), [parts = g_parts](const std::vector<std::string>& files) {
        look([chosen = files[0], parts, all = places::all()]() -> Errands::Then {
            const backup::Target to = places::in_flatpak() ? backup::Target{chosen, false} : backup::target(chosen);  // a chosen file must keep its name there
            if (all.of_app(to.file))
                return [parts] {
                    ask("backup_title", text("backup_in_app"), {{text("opt_cancel"), ui::Button::Cancel}, {text("backup_save_file"), ui::Button::Main}}, [parts](int i) {
                        if (i == 1) g_parts = parts, choose_file();
                    });
                };
            if (!to.asks) return [=] { write_to(to.file, parts); };
            return [=, words = text("pc_backup_there", {places::shown(to.file)})] { sure("backup_title", words, "pc_backup_replace", [=] { write_to(to.file, parts); }); };
        });
    });
}

// what was found is not wanted
void forget_found() {
    work("files_reading", [] {
        backup::forget();
        return Errands::Outcome{};
    });
}

void say_restored(const std::string& error, const Parts& parts, const std::vector<std::string>& refused) {
    const auto restart = [](const std::string& said) { ask("backup_title", said, {{text("res_restart_now"), ui::Button::Main}}, [](int) { want(Wish::Restart); }); };
    if (error == "restore_not_ended") return restart(text(error));
    if (!error.empty()) return failed(error);
    std::string said;
    const auto line = [&](const char* name) { said += (said.empty() ? "" : "\n") + text(name); };
    if (parts.settings) line("backup_imported_settings");
    if (parts.save) line("backup_imported_save");
    if (parts.states && refused.empty()) line("backup_imported_states");
    for (const std::string& why : refused) line(why.c_str());
    if (!parts.save && !parts.settings) return tell_now(said, "backup_title");
    restart(said + "\n" + text("backup_restarts"));
}

// Stopped before settle() it changes nothing; after that it is done, and the player has to know.
void put_back() {
    work("backup_importing", [parts = g_parts]() -> Errands::Outcome {
        if (parts.settings && !options::copy_to(settings_now())) return backup::forget(), Errands::Outcome{.now = nullptr, .say = [] { failed("files_not_written"); }};
        std::vector<std::string> refused;
        std::string error = backup::restore(parts, settings_now(), refused);
        std::error_code e;
        fs::remove(settings_now(), e);
        if (stopped()) return backup::forget(), Errands::Outcome{};
        if (error.empty()) error = backup::settle();
        const bool restarts = error.empty() ? parts.save || parts.settings : error == "restore_not_ended";
        return {.now = nullptr, .say = [=] { say_restored(error, parts, refused); }, .restarts = restarts};
    }, true);
}

std::string numbers(const std::vector<int>& of) {
    std::string s;
    for (const int n : of) s += (s.empty() ? "" : ", ") + std::to_string(n);
    return s;
}

// mine: there is a save in use, too
void show_found(const Found& found, bool mine) {
    if (!found.error.empty()) return failed(found.error, found.left_out());
    g_has = g_parts = found.parts;
    g_parts.save = found.parts.save && (!mine || !(found.parts.states || found.parts.settings));
    ui::Dialog d;
    d.title = text("backup_import_title");
    const auto say = [&](const std::string& s) { d.text += (d.text.empty() ? "" : "\n\n") + s; };
    if (g_has.save && !found.other.empty()) say(text("backup_other_region", {region(found.other), region(backup::playing())}));
    if (const std::string out = found.left_out(); !out.empty()) say(text("backup_file_damaged", {out}));
    if (g_has.save || g_has.settings) say(text("backup_import_note"));
    part(d, text(mine ? "backup_import_save" : "backup_save"), &Parts::save);
    part(d, text("backup_import_states", {numbers(found.slots)}), &Parts::states);
    part(d, text("backup_import_settings"), &Parts::settings);
    choose_parts(std::move(d), "backup_import_go", put_back, forget_found);
}

void show(std::function<Found()> how) {
    work("backup_scanning", [how]() -> Errands::Outcome {
        const Found found = how();
        if (stopped()) return backup::forget(), Errands::Outcome{};
        return {.now = nullptr, .say = [found, mine = backup::there().save] { show_found(found, mine); }};
    }, true);
}

// what a player who can choose several files at once would take out of this folder
std::vector<std::string> files_in(const std::string& folder) {
    std::vector<std::string> out;
    std::error_code e;
    for (fs::directory_iterator it(folder, e), end; !e && it != end; it.increment(e)) {
        std::error_code f;
        std::string name = it->path().filename().string();
        if (!it->is_regular_file(f)) continue;
        if (browse::has_ending(name, kLoose) || SDL_strcasestr(name.c_str(), "key") || SDL_strncasecmp(name.c_str(), "slot", 4) == 0) out.push_back(it->path().string());
    }
    return out;
}

Found read_files(std::vector<std::string> names) {
    std::error_code e;
    if (names.size() == 1 && fs::is_directory(names[0], e)) names = files_in(names[0]);
    std::vector<backup::File> files;
    for (const std::string& name : names)
        files.push_back({fs::path(name).filename().string(), ::open(name.c_str(), O_RDONLY)});
    const Found found = backup::read(files, stopped);
    for (const backup::File& f : files) if (f.fd >= 0) ::close(f.fd);
    return found;
}

void ask_files() {
    ask("opt_import", text("backup_import_how") + "\n\n" + text("pc_import_more"), {{text("opt_cancel"), ui::Button::Cancel}, {text("backup_choose_files"), ui::Button::Main}}, [](int i) {
        if (i != 1) return;
        browse::Question question{.want = browse::Want::FileOrFolder, .endings = kLoose, .loose = kLoose};
        question.endings.push_back("zip");
        chooser::open(window(), text("backup_choose_files"), kAny, std::move(question), [](const std::vector<std::string>& files) { show([files] { return read_files(files); }); });
    });
}

void ask_folder() {
    const fs::path home = browse::home();
    chooser::folder(window(), text("backup_dolphin"), {.want = browse::Want::Folder, .also = {{"Dolphin", home / ".local/share/dolphin-emu"}, {"Dolphin (Flatpak)", home / ".var/app/org.DolphinEmu.dolphin-emu/data/dolphin-emu"}}},
                    [](const std::vector<std::string>& chosen) { show([folder = chosen[0]] { return backup::read_folder(folder, stopped); }); });
}

std::vector<Row> restore_page() {
    return {title("opt_import"), {.kind = Row::Open, .label = text("backup_choose_files"), .act = [](int) { ask_files(); }},
            {.kind = Row::Open, .label = text("backup_dolphin"), .hint = text("backup_dolphin_hint"), .act = [](int) { ask_folder(); }}};
}

void bring_back(const std::string& id) {
    work("backup_scanning", [id]() -> Errands::Outcome {
        const Found found = backup::read_kept(id);
        if (stopped()) return backup::forget(), Errands::Outcome{};
        return {.now = nullptr, .say = [found] {
                    if (!found.error.empty()) return failed(found.error);
                    g_parts = {.save = true};
                    put_back();
                }};
    }, true);
}

std::string about(const backup::Kept::Of& f) {
    char played[32];
    snprintf(played, sizeof played, "%d:%02d", f.look.minutes / 60, f.look.minutes % 60);
    return text("kept_save_file", {std::to_string(f.file), std::to_string(f.look.level)}) + ", " + text("save_played", {played});
}

std::vector<Row> kept_page() {
    std::vector<Row> rows = {title("opt_kept_saves")};
    for (const backup::Kept& k : g_kept) {
        std::string what = k.whole ? text("kept_save_whole") : "";
        for (const auto& f : k.files) what += (what.empty() ? "" : "\n") + about(f);
        const std::string when = date(SDL_SECONDS_TO_NS((SDL_Time)k.saved));
        rows.push_back({.kind = Row::Open, .label = when, .hint = what, .act = [id = k.id, when, what](int) {
                            ask("kept_save_title", what + "\n" + text("kept_save_text", {when}), {{text("opt_cancel"), ui::Button::Cancel}, {text("kept_save_go"), ui::Button::Main}}, [id](int i) {
                                if (i == 1) bring_back(id);
                            });
                        }});
    }
    if (rows.size() == 1) rows.push_back({.kind = Row::Note, .label = text("kept_saves_none")});
    return rows;
}

void open_kept() {
    look([] {
        return [all = backup::kept()] {
            g_kept = all;
            g_view.open(kept_page);
        };
    });
}

void ask_parts(const Parts& there, uint64_t states_size) {
    g_has = there;
    g_has.settings = true;
    g_parts = g_has;
    ui::Dialog d;
    d.title = text("opt_export");
    part(d, text("backup_save"), &Parts::save);
    part(d, text("backup_states", {std::to_string((states_size + (1 << 19)) >> 20)}), &Parts::states);
    part(d, text("backup_settings"), &Parts::settings);
    choose_parts(std::move(d), "backup_save_file", choose_file, [] {});
}

void back_up() {
    look([] { return [there = backup::there(), size = backup::states_size()] { ask_parts(there, size); }; });
}

}  // namespace

std::vector<ui::Row> rows() {
    return {{.kind = Row::Open, .label = text("opt_kept_saves"), .hint = text("opt_kept_saves_hint"), .act = [](int) { open_kept(); }},
            {.kind = Row::Open, .label = text("opt_export"), .hint = text("opt_export_hint"), .act = [](int) { back_up(); }},
            {.kind = Row::Open, .label = text("opt_import"), .hint = text("opt_import_hint"), .act = [](int) { g_view.open(restore_page); }}};
}

void look(Errands::Read read) { g_errands.look(std::move(read)); }
void work(const char* status, Errands::Change change, bool can_stop) { g_errands.work(status, std::move(change), can_stop); }
bool stopped() { return g_errands.stopped(); }
bool working() { return g_errands.working(); }
void stop() { g_errands.stop(); }

void tick() {
    if (is_open()) chooser::tick();
    g_errands.tick();
}

void reset() {
    chooser::forget();
    g_errands.leave();
}

}  // namespace desktop::files_menu
