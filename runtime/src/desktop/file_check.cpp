#include "file_check.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>

#include "../disc/image.h"
#include "../on_thread.h"
#include "../runtime.h"
#include "browse.h"
#include "rows.h"

namespace desktop::file_check {
namespace {

using namespace menu;

// Shared with the thread that reads: a drive that has gone can hold it for good, and it is left behind then
struct Check {
    explicit Check(const std::string& file) : game(file) {}
    const std::string game;
    std::atomic<bool> stop{false}, finished{false};
    std::atomic<int> done{0};
    disc::Checked found;
    bool gone = false;  // the file is not there
};

void read(Check& c) {
    static std::timed_mutex unpacks;  // one that was left can still be unpacking to the same folder
    std::unique_lock one(unpacks, std::defer_lock);
    while (browse::is_archive(c.game) && !c.stop && !one.try_lock_for(std::chrono::milliseconds(100))) {}
    if (c.stop) return;
    c.found = disc::check(c.game, config::cache_dir + "/disc", [&c](uint64_t done, uint64_t all) {
        c.done = (int)(done * 100 / std::max<uint64_t>(all, 1));
        return !c.stop;
    });
    std::error_code e;
    if (!c.found.why.empty()) LOG("[game] can't be checked: %s", c.found.why.c_str());
    c.gone = !c.found.why.empty() && !std::filesystem::exists(c.game, e);
}

std::shared_ptr<Check> begin(const std::string& game) {
    const auto check = std::make_shared<Check>(game);
    on_thread([check] {
        read(*check);
        return check->finished = true;
    });
    return check;
}

std::string result(const Check& c) {
    if (c.found.whole) return text(c.found.sums ? "check_ok" : "check_read_only");
    const std::string name = std::filesystem::path(c.game).filename().string();
    if (!c.found.why.empty()) return c.gone ? text("game_gone", {name}) : text("game_unreadable");
    return text("check_damaged", {c.found.part.empty() ? name : c.found.part});
}

std::shared_ptr<Check> g_check;
int g_shown = 0;

ui::Dialog running(int done) {
    ui::Dialog d;
    d.title = text("opt_check_game");
    d.text = text("check_game_running", {std::to_string(done)});
    d.buttons = {{text("check_stop"), ui::Button::Cancel}};
    return d;
}

}  // namespace

bool ask(Stage& stage, const std::string& game) {
    const auto check = begin(game);
    ui::SetupPage page;
    page.status = text("opt_check_game");
    Stage::Job job;
    job.progress = [&] { return (float)check->done / 100; };
    job.stop = text("check_stop");
    job.work = [&] { while (!check->finished && !check->stop) SDL_Delay(20); };
    job.cancel = [&] { check->stop = true; };
    if (stage.work(page, job) == Stage::Work::Closed) return false;
    if (check->stop) return true;
    ui::Dialog d;
    d.title = text("opt_check_game");
    d.text = result(*check);
    d.buttons = {{text("opt_ok"), ui::Button::Close}};
    return stage.ask(d) != Stage::kClosed;
}

void start(const std::string& game) {
    reset();
    g_check = begin(game);
    g_shown = 0;
    g_view.ask(running(g_shown), [](int) { reset(); });
}

void tick() {
    if (!g_check) return;
    if (!g_check->finished) {
        if (const int done = g_check->done; done != g_shown) g_view.say(running(g_shown = done));
        return;
    }
    const std::string said = result(*g_check);
    g_check.reset();
    g_view.dismiss();
    tell_now(said, "opt_check_game");
}

void reset() {
    if (g_check) g_check->stop = true;
    g_check = nullptr;
}

}  // namespace desktop::file_check
