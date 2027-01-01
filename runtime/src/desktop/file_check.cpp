#include "file_check.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <thread>

#include "../disc/image.h"
#include "../runtime.h"
#include "rows.h"

namespace desktop::file_check {
namespace {

using namespace menu;

class Check {
public:
    explicit Check(const std::string& game) : game_(game), thread_([this] {
        found_ = disc::check(game_, config::cache_dir + "/disc", [this](uint64_t done, uint64_t all) {
            done_ = (int)(done * 100 / std::max<uint64_t>(all, 1));
            return !stop_;
        });
        std::error_code e;
        if (!found_.why.empty()) LOG("[game] can't be checked: %s", found_.why.c_str());
        gone_ = !found_.why.empty() && !std::filesystem::exists(game_, e);
        finished_ = true;
    }) {}
    ~Check() {
        stop_ = true;
        thread_.join();
    }
    void stop() { stop_ = true; }
    bool finished() const { return finished_; }
    int done() const { return done_; }
    bool stopped() const { return found_.stopped; }
    std::string result() const {
        if (found_.whole) return text(found_.sums ? "check_ok" : "check_read_only");
        const std::string name = std::filesystem::path(game_).filename().string();
        if (!found_.why.empty()) return gone_ ? text("game_gone", {name}) : text("game_unreadable");
        return text("check_damaged", {found_.part.empty() ? name : found_.part});
    }

private:
    const std::string game_;
    std::atomic<bool> stop_{false}, finished_{false};
    std::atomic<int> done_{0};
    disc::Checked found_;
    bool gone_ = false;  // the file is not there
    std::thread thread_;
};

std::unique_ptr<Check> g_check;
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
    std::string said;
    {
        Check check(game);
        ui::SetupPage page;
        page.status = text("opt_check_game");
        Stage::Job job;
        job.progress = [&] { return (float)check.done() / 100; };
        job.stop = text("check_stop");
        job.work = [&] { while (!check.finished()) SDL_Delay(20); };
        job.cancel = [&] { check.stop(); };
        if (stage.work(page, job) == Stage::Work::Closed) return false;
        if (check.stopped()) return true;
        said = check.result();
    }
    ui::Dialog d;
    d.title = text("opt_check_game");
    d.text = said;
    d.buttons = {{text("opt_ok"), ui::Button::Close}};
    return stage.ask(d) != Stage::kClosed;
}

void start(const std::string& game) {
    g_check = std::make_unique<Check>(game);
    g_shown = 0;
    g_view.ask(running(g_shown), [](int) { g_check.reset(); });
}

void tick() {
    if (!g_check) return;
    if (!g_check->finished()) {
        if (const int done = g_check->done(); done != g_shown) g_view.say(running(g_shown = done));
        return;
    }
    const std::string said = g_check->result();
    g_check.reset();
    g_view.dismiss();
    tell_now(said, "opt_check_game");
}

void reset() { g_check.reset(); }

}  // namespace desktop::file_check
