#include "folders_menu.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "chooser.h"
#include "desktop.h"
#include "files_menu.h"
#include "places.h"
#include "rows.h"

namespace desktop::folders_menu {
namespace {

namespace fs = std::filesystem;
using namespace menu;
using folders::Fit;
using folders::Kind;
using places::shown;
using ui::Button;

using Then = Errands::Then;

// of the player's folders, for the page
struct Seen {
    std::string at[folders::kKinds], portable;
    struct Old {
        folders::Old folder;
        std::string at;
    };
    std::vector<Old> old;
};
Seen g_seen;

Seen see(const folders::Places& all) {
    Seen s;
    for (int k = 0; k < folders::kKinds; k++) s.at[k] = shown(all.at((Kind)k));
    if (!places::portable().empty() && !places::by_launcher()) s.portable = shown(places::portable());
    for (const folders::Old& o : all.old()) s.old.push_back({o, shown(o.at)});
    return s;
}

// A change works on a list of the folders of its own, which takes the place of the one in use when it has ended
void start_again(const folders::Job& job) {
    files_menu::work("files_reading", [job]() -> Errands::Outcome {
        folders::Places all = places::all();
        if (!all.want(job)) return {.now = nullptr, .say = [] { tell_now(text("folder_not_saved")); }};
        folders::Job taken;
        if (files_menu::stopped()) return all.take(taken), Errands::Outcome{};
        return {.now = [all] { places::all() = all; }, .say = [] { want(Wish::Restart); }, .restarts = true};
    }, true);
}

Then ask_change(const std::string& words, std::vector<Button> buttons, std::vector<folders::Job> jobs, const char* head = "folder_change_title") {
    buttons.insert(buttons.begin(), {text("opt_cancel"), Button::Cancel});
    return [=] {
        ask(head, words + "\n\n" + text("folder_restart"), buttons, [jobs](int i) {
            if (i >= 1 && i <= (int)jobs.size()) start_again(jobs[(size_t)i - 1]);
        });
    };
}

// Looks at both folders
Then change(const folders::Places& all, Kind kind, const fs::path& to) {
    const fs::path now = all.at(kind);
    const Fit fit = all.fit(kind, to);
    if (fit != Fit::Good)
        return [words = text(fit == Fit::Same ? "folder_same" : fit == Fit::Inside ? "folder_inside" : "folder_read_only", {shown(to.parent_path())})] { tell_now(words); };
    const bool there = folders::holds(kind, to), mine = folders::holds(kind, now);
    const folders::Job use{kind, false, to}, copy{kind, true, to};
    if (!there && !mine) return ask_change(text("folder_use", {shown(to)}), {{text("folder_change"), Button::Normal}}, {use});
    if (!there) {
        const std::string size = std::to_string((folders::size_of(kind, now) + (1 << 20) - 1) >> 20);
        return ask_change(text("folder_use", {shown(to)}) + "\n\n" + text("folder_copied", {size}) + " " + text("folder_old_stay", {shown(now)}),
                          {{text("folder_change"), Button::Normal}}, {copy});
    }
    if (!mine) return ask_change(text("folder_there_only", {shown(to), places::day(folders::changed(kind, to))}), {{text("folder_use_those"), Button::Normal}}, {use});
    const int64_t a = folders::changed(kind, to), b = folders::changed(kind, now);
    const auto day = [](int64_t at, int64_t other) { return folders::newer(at, other) ? text("folder_newer", {places::day(at)}) : places::day(at); };
    return ask_change(text("folder_there", {shown(to), day(a, b), day(b, a), shown(now)}),
               {{text("folder_use_those"), Button::Normal}, {text("folder_copy_mine"), Button::Normal}}, {use, copy}, "folder_both_title");
}

void choose(Kind kind) {
    chooser::folder(window(), text("folder_choose"), {.want = browse::Want::NewPlace}, [kind](const std::vector<std::string>& chosen) {
        files_menu::look([kind, at = fs::path(chosen[0]), all = places::all()] { return change(all, kind, all.in(kind, folders::base_of(kind, at))); });
    });
}

void open_folder(Kind kind) {
    files_menu::look([at = places::all().at(kind)]() mutable -> Then {
        if (browse::away(at)) return [] { tell_now(text("folder_not_opened")); };
        std::error_code e;
        if (!fs::is_directory(at, e)) at = at.parent_path();
        std::string address = "file://";
        const std::string path = fs::absolute(at, e).generic_string();
        if (!path.starts_with('/')) address += '/';
        for (const unsigned char c : path) {
            char out[4];
            snprintf(out, sizeof out, isalnum(c) || strchr("/:-_.~", c) ? "%c" : "%%%02X", c);
            address += out;
        }
        return [address, path] {
            if (!SDL_OpenURL(address.c_str())) tell_now(text("folder_not_opened") + "\n\n" + path);
        };
    });
}

void show(Kind kind) {
    std::vector<Button> buttons = {{text("opt_cancel"), Button::Cancel}, {text("folder_open"), Button::Normal}};
    const bool custom = places::all().custom(kind);
    if (custom) buttons.push_back({text("folder_usual"), Button::Normal});
    buttons.push_back({text("folder_choose"), Button::Normal});
    ask_titled(places::label(kind), text("folder_now", {g_seen.at[(int)kind]}), buttons, [kind, custom](int i) {
        if (i == 1) open_folder(kind);
        else if (i == 2 && custom) files_menu::look([kind, all = places::all()] { return change(all, kind, all.standard(kind)); });
        else if (i >= 2) choose(kind);
    });
}

void drop(const folders::Old& o) {
    files_menu::work("folder_deleting", [o]() -> Errands::Outcome {
        folders::Places all = places::all();
        const bool gone = all.drop_old(o);
        return {.now = [all, seen = see(all)] {
                    places::all() = all;
                    g_seen = seen;
                    refill();
                }, .say = gone ? Then() : [] { tell_now(text("pc_not_deleted")); }};
    });
}

std::vector<Row> page() {
    std::vector<Row> rows = {title("folders_title")};
    if (!g_seen.portable.empty()) rows.push_back({.kind = Row::Note, .label = text("portable_on", {g_seen.portable})});
    if (places::from_hidden_copy()) rows.push_back({.kind = Row::Note, .label = text("portable_hidden")});
    for (int k = 0; k < folders::kKinds; k++) {
        const Kind kind = (Kind)k;
        rows.push_back({.kind = Row::Open, .label = places::label(kind), .hint = g_seen.at[k], .act = [kind](int) { show(kind); }});
    }
    if (!g_seen.old.empty()) rows.push_back(heading("folder_old"));
    for (const auto& [o, at] : g_seen.old) {
        if (o.newer) {
            rows.push_back({.kind = Row::Open, .label = places::label(o.kind), .hint = text("folder_newer_files", {at}), .act = [o = o](int) { files_menu::look([o, all = places::all()] { return change(all, o.kind, o.at); }); }});
            continue;
        }
        rows.push_back({.kind = Row::Delete, .label = places::label(o.kind), .hint = at, .values = {text("delete_save_go")}, .act = [o = o, at = at](int) {
                            sure("folder_old_title", text("folder_old_text", {at}), "delete_save_go", [o] { drop(o); });
                        }});
    }
    return rows;
}

}  // namespace

ui::Row row() {
    return {.kind = Row::Open, .label = text("folders_title"), .hint = text("folders_hint"), .act = [](int) {
                files_menu::look([all = places::all()] {
                    return [seen = see(all)] {
                        g_seen = seen;
                        g_view.open(page);
                    };
                });
            }};
}

}  // namespace desktop::folders_menu
