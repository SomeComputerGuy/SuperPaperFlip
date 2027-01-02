#include "best_menu.h"

#include <SDL3/SDL.h>

#include <utility>

#include "../best_settings.h"
#include "../live.h"
#include "desktop.h"
#include "rows.h"

namespace desktop::best_menu {
namespace {

using namespace menu;
using best_settings::State;
using ui::Button;

struct Named {
    const char *option, *label;
    std::vector<const char*> values;  // none: a resolution
};
const std::vector<Named> kNamed = {{"res_lines", "opt_resolution", {}}, {"paper_shadows", "opt_paper_shadows", {"opt_off", "look_light", "look_strong"}}, {"smaa", "opt_edge_smoothing", {"opt_off", "SMAA"}},
                                   {"fsr", "opt_enlarging", {"opt_enlarging_usual", "FSR 1"}}};

constexpr Uint64 kStands = 10000;  // until the game stands still: it may be writing its save

bool g_running = false, g_stopping = false;
Uint64 g_begin_until = 0;  // not measuring yet

std::string rate_name() { return std::to_string(live::frame_rate()) + " FPS"; }

std::string value_name(const Named& n, int value) {
    if (n.values.empty()) return menu::resolution_name(value);
    const std::string name = n.values[(size_t)std::clamp(value, 0, (int)n.values.size() - 1)];
    return name == "SMAA" || name == "FSR 1" ? name : text(name);
}

ui::Dialog running(const best_settings::Report& r) {
    ui::Dialog q;
    q.title = text("opt_best");
    if (g_stopping) {
        q.text = text("compile_stopping");
        return q;
    }
    q.text = r.left ? text("best_running", {std::to_string(r.percent), std::to_string(r.left)}) : text("best_starting");
    q.buttons = {{text("work_stop"), Button::Red}};
    return q;
}

bool begin() {
    best_settings::Values now;
    for (const Named& n : kNamed) now[n.option] = options::number(n.option, 0);
    windows::tell_display();
    if (!best_settings::start(now)) return false;
    g_begin_until = 0;
    return true;
}

void start() {
    g_running = true;
    g_stopping = false;
    g_begin_until = SDL_GetTicks() + kStands;
    g_view.ask(running({}), [](int) {
        best_settings::cancel();
        g_stopping = true;
        g_view.ask(running({}), {});
    });
}

void show(const best_settings::Report& r) {
    const std::string rate = rate_name(), left_out = r.memory ? "\n\n" + text("best_left_out") : "";
    switch (r.state) {
    case State::Same: return tell_now(text("best_same", {rate}) + left_out, "opt_best");
    case State::Processor: return tell_now(text("best_processor", {rate}), "opt_best");
    case State::Later: return tell_now(text("best_later"), "opt_best");
    case State::Other: return tell_now(text("best_other", {rate}), "opt_best");
    case State::Edge: return tell_now(text("best_edge", {rate}), "opt_best");
    case State::Heavier: return tell_now(text("best_heavier", {rate}), "opt_best");
    case State::Memory: return tell_now(text("best_memory"), "opt_best");
    case State::Idle: return;
    case State::Lightest:
        if (r.values.empty()) return tell_now(text("best_lightest_same", {rate}), "opt_best");
        break;
    case State::Found:
    case State::Step: break;
    default: return tell_now(text("best_failed"), "opt_best");
    }
    std::string words = text(r.state == State::Found ? "best_found" : r.state == State::Step ? "best_step" : "best_lightest", {rate}) + "\n";
    for (const Named& n : kNamed)
        if (const auto it = r.values.find(n.option); it != r.values.end())
            words += "\n" + text("best_line", {text(n.label), value_name(n, it->second), value_name(n, options::number(n.option, 0))});
    words += left_out;
    const int taken = r.state == State::Lightest ? 0 : 1;
    const Button keep{text("best_keep"), taken ? Button::Cancel : Button::Main}, take{text("best_use"), taken ? Button::Main : Button::Normal};
    ask("opt_best", words, taken ? std::vector{keep, take} : std::vector{take, keep}, [r, taken](int i) {
        if (i != taken) return;
        for (const auto& [name, value] : r.values) options::set(name, value);
        g_view.refill();
    });
}

}  // namespace

ui::Row row() {
    return {.kind = Row::Open, .label = text("opt_best"), .hint = text("opt_best_hint"), .act = [](int) {
                ask("opt_best", text("best_ask", {rate_name()}), {{text("opt_cancel"), Button::Cancel}, {text("best_go"), Button::Main}}, [](int i) {
                    if (i == 1) start();
                });
            }};
}

ui::Row hint_row() {
    Row r = toggle("opt_slow_hint", "opt_slow_hint_hint", "slow_hint", true);
    r.indent = true;
    return r;
}

void offer() {
    open_with([] {
        ask("opt_best", text("best_ask", {rate_name()}), {{text("opt_cancel"), Button::Cancel}, {text("slow_hint_never"), Button::Normal}, {text("best_go"), Button::Main}}, [](int i) {
            if (i == 1) options::set("slow_hint", 0);
            if (i == 2) start();
        });
    });
}

void tick() {
    if (!g_running) return;
    if (g_begin_until) {
        if (!g_stopping && (begin() || SDL_GetTicks() < g_begin_until)) return;
        g_begin_until = 0;
        g_running = false;
        g_view.dismiss();
        if (!g_stopping) tell_now(text("best_failed"), "opt_best");
        return;
    }
    const best_settings::Report r = best_settings::report();
    if (r.state == State::Running) {
        if (g_view.asking() || g_stopping) g_view.say(running(r));
        return;
    }
    g_running = false;
    g_view.dismiss();
    if (!g_stopping) show(r);
}

void reset() {
    g_begin_until = 0;
    if (std::exchange(g_running, false)) best_settings::cancel();
}

}  // namespace desktop::best_menu
