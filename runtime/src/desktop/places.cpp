#include "places.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <future>
#include <thread>

#include "../platform.h"
#include "../ui/texts.h"

namespace desktop::places {
namespace {

namespace fs = std::filesystem;
using folders::Kind;
using ui::Button;
using ui::text;

constexpr uint64_t kMegabyte = 1 << 20;
fs::path g_data;
constexpr auto kQuick = std::chrono::milliseconds(1000), kShown = std::chrono::milliseconds(1500);  // a page is shown for a longer copy, and then so long at least

fs::path program_folder() {
    const char* base = SDL_GetBasePath();
    const fs::path at = fs::path(base ? base : ".");
    return at.has_filename() ? at : at.parent_path();
}

fs::path beside_program() {
    const fs::path at = program_folder();
#ifdef __linux__
    if (const fs::path image = app_image(); !image.empty()) return image.parent_path();
#elif defined(__APPLE__)
    if (const fs::path bundle = at.parent_path().parent_path(); bundle.extension() == ".app") return bundle.parent_path();
#endif
    return at;
}

int ask(Stage& stage, const char* title, const std::string& words, std::vector<Button> buttons, int first = -1) {
    ui::Dialog q;
    q.title = text(title);
    q.text = words;
    q.buttons = std::move(buttons);
    q.first = first;
    q.cancel = -1;
    return stage.ask(std::move(q));
}

std::string megabytes(uint64_t bytes) { return std::to_string((bytes + kMegabyte - 1) / kMegabyte); }

}  // namespace

folders::Places& all() {
    static folders::Places places;
    return places;
}

fs::path app_image() {
    const char *image = getenv("APPIMAGE"), *mount = getenv("APPDIR");
    return image && mount && *mount && *program_folder().lexically_relative(mount).begin() != ".." ? fs::path(image) : fs::path();
}

bool by_launcher() {
    const char* set = getenv("RECOMPLAUNCHER");
    return set && !strcmp(set, "1");
}

const fs::path& portable() {
    static const fs::path found = [] {
        if (const char* data = getenv("RECOMPLAUNCHER_DATA"); by_launcher() && data && *data) return fs::path(data);
        std::error_code e;
        const fs::path at = beside_program() / "portable";
        return fs::is_directory(at, e) ? at : fs::path();
    }();
    return found;
}

bool from_hidden_copy() {
#ifdef __APPLE__
    return beside_program().string().find("/AppTranslocation/") != std::string::npos;
#else
    return false;
#endif
}

std::string shown(const fs::path& path) { return fs::path(path).make_preferred().string(); }

std::string label(Kind kind) {
    static const char* const names[] = {"folder_save", "opt_page_states", "backup_import_settings"};
    return text(names[(int)kind]);
}

std::string day(int64_t at) {
    const time_t time = (time_t)at;
    struct tm t;
    char out[32];
    localtime_r(&time, &t);
    strftime(out, sizeof out, "%Y-%m-%d %H:%M", &t);
    return out;
}

void load(const fs::path& data, const std::vector<fs::path>& closed) {
    g_data = data;
    all().load(data / "folders", data, closed, !portable().empty());
}

fs::path unfinished_backup() { return g_data / "backup-unfinished"; }

bool lock() {
    for (const Kind kind : {Kind::Save, Kind::States}) {
        if (!all().custom(kind) || all().missing(kind)) continue;
        std::error_code e;
        const fs::path base = all().at(kind).parent_path(), found = fs::canonical(base, e);
        if (!platform::lock_file(((e ? base : found) / ".superpaperflip.lock").string(), false)) return false;
    }
    return true;
}

bool reachable(Stage& stage, const windows::Options& options) {
    for (;;) {
        std::vector<Kind> gone;
        std::string where;
        for (const Kind kind : {Kind::Save, Kind::States, Kind::Settings})
            if (all().missing(kind)) {
                gone.push_back(kind);
                where += (where.empty() ? "" : "\n") + label(kind) + ": " + shown(all().at(kind));
            }
        if (gone.empty()) return true;
        if (!stage.is_open() && !stage.open(options)) return false;
        const int i = ask(stage, "folder_missing_title", text("folder_missing_text", {where}),
                          {{text("opt_quit"), Button::Cancel}, {text("folder_usual"), Button::Normal}, {text("folder_try_again"), Button::Main}}, 2);
        if (i == Stage::kClosed || i == 0) return false;
        if (i != 1) continue;
        std::string words;
        if (std::find(gone.begin(), gone.end(), Kind::Save) != gone.end()) {
            const fs::path usual = all().standard(Kind::Save);
            words = (folders::holds(Kind::Save, usual) ? text("folder_missing_save", {day(folders::changed(Kind::Save, usual))}) : text("folder_missing_no_save")) + "\n\n";
        }
        const int sure = ask(stage, "folder_missing_sure", words + text("folder_missing_back"), {{text("opt_back"), Button::Cancel}, {text("folder_usual"), Button::Normal}}, 0);
        if (sure == Stage::kClosed) return false;
        if (sure != 1) continue;
        bool noted = true;
        for (const Kind kind : gone) noted &= all().set(kind, all().standard(kind));
        if (!noted && ask(stage, "folder_failed_title", text("folder_not_saved"), {{text("opt_ok"), Button::Main}}) == Stage::kClosed) return false;
    }
}

bool change(Stage& stage, const windows::Options& options) {
    folders::Job job;
    const folders::Waits waits = all().take(job);
    if (waits == folders::Waits::Nothing) return true;
    const fs::path from = all().at(job.kind);
    const auto failed = [&](const std::string& why) {
        if (!stage.is_open() && !stage.open(options)) return false;
        return ask(stage, "folder_failed_title", why + "\n\n" + text("folder_failed_text", {shown(from)}), {{text("opt_ok"), Button::Main}}) != Stage::kClosed;
    };
    if (waits == folders::Waits::Stuck) return failed(text("folder_not_saved"));
    folders::Copy copy;
    std::atomic<float> done{0};
    std::atomic<bool> stop{false};
    copy.progress = [&](uint64_t at, uint64_t total) {
        done = total ? (float)((double)at / (double)total) : 0;
        return !stop;
    };
    std::future<folders::Result> running = std::async(std::launch::async, [&] { return all().run(job, copy); });
    if (running.wait_for(kQuick) != std::future_status::ready) {
        if (!stage.is_open() && !stage.open(options)) return stop = true, false;
        ui::SetupPage page;
        page.status = text("folder_copying");
        const Stage::Work end = stage.work(page, {.info = text("folder_copy_info"), .stop_title = text("folder_stop_title"), .stop_text = text("folder_stop_text"), .progress = [&] { return done.load(); },
            .work = [&] {
                std::this_thread::sleep_for(kShown);
                running.wait();
            }, .cancel = [&] { stop = true; }});
        if (end == Stage::Work::Closed) return false;
    }
    const folders::Result result = running.get();
    if (result == folders::Result::Done || result == folders::Result::Stopped) return true;
    const std::string why = result == folders::Result::NoSpace ? text("space_text", {megabytes(copy.need), megabytes(copy.free), megabytes(copy.need - std::min(copy.need, copy.free))})
                            : text(result == folders::Result::Different ? "folder_different" : result == folders::Result::NotNoted ? "folder_not_saved" : "folder_not_written");
    return failed(why);
}

}  // namespace desktop::places
