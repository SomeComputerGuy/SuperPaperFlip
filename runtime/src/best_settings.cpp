#include "best_settings.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include "best_search.h"
#include "live.h"
#include "platform.h"
#include "runtime.h"
#include "vk/vk.h"

namespace best_settings {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kWarm = 8000, kSettle = 300, kSample = 1000, kSlice = 100, kLongest = 100000, kShaders = 15000;

struct Stopped {};

struct Run {
    std::atomic<bool> stop{false};
    Clock::time_point began;
    Report report;
};

std::mutex g_mutex;
std::condition_variable g_changed;
std::shared_ptr<Run> g_run;  // the last one started
int g_alive = 0;             // the one before may still be bringing the picture back

double since_ms(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

void progress(Run& run, int percent) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Report& r = run.report;
    r.percent = std::max(r.percent, std::min(percent, 99));
    const double passed = since_ms(run.began) / 1000;
    r.left = (int)std::lround(r.percent < 15 ? std::max(5.0, 50 - passed) : std::max(1.0, passed * (100 - r.percent) / r.percent));
}

void use(const Values& v) {
    for (const auto& [option, value] : v) {
        if (option == kLines) live::set_lines(value);
        else live::set_look(option, value);
    }
}

World world() {
    const live::Play p = live::last_play();
    const World w{live::frame_rate(), live::display_lines(), {p.current, p.steady, p.game_ms, p.between_fixed_ms, p.between_sized_ms}, p.between};
    LOG("[best] %d pictures a second wanted, %.0f lines fill the display; the last second of play%s: %.1f, the game's thread %.2f ms a picture, in between %.2f ms + %.2f at 480 lines", w.target, w.display,
        p.current ? "" : " (not whole)", p.steady, p.game_ms, p.between_fixed_ms, p.between_sized_ms);
    return w;
}

// The picture the game stands still at, drawn with the settings asked for
class Pictures : public Bench {
public:
    Pictures(Run& run, double display) : run_(run), display_(display) {}
    Load measure(const Values& v, bool heat, int from, int to) override {
        use(v);
        const int warm = heat ? kWarm : 0;
        const Clock::time_point began = Clock::now();
        const auto slice = [&] {
            if (run_.stop) throw Stopped{};
            live::PictureTimes t = live::draw_picture_for(kSlice);
            const double all = std::max(warm, kSettle) + kSample;
            progress(run_, from + (int)((to - from) * std::min(1.0, since_ms(began) / all)));
            memory_.pictures = (double)t.bytes / (1 << 20);
            memory_.lines = v.at(kLines) ? v.at(kLines) : display_;
            return t;
        };
        std::vector<float> ms;
        double gpu = 0, whole_for = 0, sampled = 0;
        while (sampled < kSample || ms.size() < 10) {
            if (since_ms(began) > kShaders + warm) {
                LOG("[best] parts of the picture are still missing: not measured");
                return {.whole = false};
            }
            const Clock::time_point t0 = Clock::now();
            const live::PictureTimes t = slice();
            const double took = since_ms(t0);
            if (!t.whole) {
                whole_for = gpu = sampled = 0;
                ms.clear();
                continue;
            }
            whole_for += took;
            if (whole_for < kSettle || since_ms(began) < warm) continue;
            sampled += took;
            ms.insert(ms.end(), t.ms.begin(), t.ms.end());
            gpu += t.gpu_ms;
        }
        std::nth_element(ms.begin(), ms.begin() + ms.size() / 2, ms.end());
        const Load l{.ms = ms[ms.size() / 2], .gpu = gpu / (double)ms.size()};
        std::string words;
        for (const auto& [name, value] : v) words += " " + name + " " + std::to_string(value);
        LOG("[best]%s: %.2f ms a picture, graphics chip %.2f, %zu pictures", words.c_str(), l.ms, l.gpu, ms.size());
        return l;
    }
    Memory memory() override {
        memory_.room = gfx::memory_room();
        memory_.line = gfx::memory_line();
        LOG("[best] memory: %d MB free, %d stay free, the pictures take %.0f at %.0f lines", memory_.room, memory_.line, memory_.pictures, memory_.lines);
        return memory_;
    }
    bool late() override { return since_ms(run_.began) > kLongest * 0.75; }

private:
    Run& run_;
    const double display_;
    Memory memory_;
};

Report search(Run& run, const Values& now) {
    if (run.stop) return {};
    run.began = Clock::now();
    const World w = world();
    if (!Search::played(w)) return {.state = State::Later};
    const live::Kept kept = live::keep_picture();
    if (kept != live::Kept::Yes) return {.state = kept == live::Kept::NoMemory ? State::Memory : State::Failed};
    Report r;
    gfx::hold_dynamic_resolution(true);
    try {
        Pictures pictures(run, w.display);
        r = Search(now, w, pictures).run();
    } catch (const Stopped&) {
    }
    use(now);
    live::bring_picture_back();
    gfx::hold_dynamic_resolution(false);
    return run.stop ? Report{} : r;
}

}  // namespace

const std::vector<std::string>& options() {
    static const std::vector<std::string> all = [] {
        std::vector<std::string> v = {kLines};
        for (const Look& l : kLooks) v.push_back(l.option);
        return v;
    }();
    return all;
}

bool start(const Values& now) {
    for (const std::string& o : options())
        if (!now.contains(o)) return false;
    const auto run = std::make_shared<Run>();
    run->report.state = State::Running;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (!live::stands_still()) return false;  // looked at here: before the game goes on it calls stop()
        if (g_run) g_run->stop = true;
        g_run = run;
        g_alive++;
    }
    g_changed.notify_all();
    std::thread([run, now] {
        platform::set_thread_name("best settings");
        static std::mutex one;
        std::lock_guard<std::mutex> turn(one);
        const Clock::time_point began = Clock::now();
        const Report r = search(*run, now);
        LOG("[best] over after %.0f s, state %d", since_ms(began) / 1000, (int)r.state);
        std::lock_guard<std::mutex> lk(g_mutex);
        run->report = r;
        g_alive--;
        g_changed.notify_all();
    }).detach();
    return true;
}

void cancel() {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_run) g_run->stop = true;
}

void stop() {
    std::unique_lock<std::mutex> lk(g_mutex);
    g_changed.wait(lk, [] {
        if (g_run) g_run->stop = true;
        return !g_alive;
    });
}

Report report() {
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_run ? g_run->report : Report{};
}

}  // namespace best_settings
