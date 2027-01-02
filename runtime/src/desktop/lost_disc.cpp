#include "lost_disc.h"

#include <future>

#include "../live.h"
#include "../on_thread.h"
#include "rows.h"

namespace desktop::lost_disc {
namespace {

using namespace menu;

constexpr Uint64 kLong = 3000;

game::Game* g_game = nullptr;
std::future<std::string> g_trying;
Uint64 g_since = 0;    // it does
bool g_waits = false;
bool g_slow = false;   // it has taken so long that the player may quit instead

void try_again() {
    g_since = SDL_GetTicks();
    g_slow = false;
    g_trying = on_thread([game = g_game] {
        const std::string why = game->renew(game->source().path);
        if (why.empty()) live::disc_back();
        return why;
    });
}

// `why`: what came of the last try, "" before the first one
ui::Dialog question(const std::string& why) {
    ui::Dialog d;
    d.title = text("disc_lost_title");
    if (why == "disc_lost_damaged") d.text = text("disc_lost_damaged");
    else d.text = (why.empty() ? "" : text(why == "disc_lost_other" || why == "game_wrong" ? "disc_lost_other" : "disc_lost_still") + "\n\n") + text("disc_lost_text");
    d.buttons = {{text("opt_quit"), ui::Button::Normal}, {text("folder_try_again"), ui::Button::Main}};
    d.first = 1;
    d.cancel = -1;
    return d;
}

// The button comes late: a second press of "Try again" must not end the game.
void wait_for_it() {
    g_waits = true;
    ui::Dialog d;
    d.title = text("disc_lost_title");
    d.text = text("disc_trying");
    if (g_slow) d.buttons = {{text("opt_quit"), ui::Button::Normal}};
    d.cancel = -1;
    g_view.ask(d, [](int i) { i < 0 ? wait_for_it() : want(Wish::Quit); });
}

void ask_about(const std::string& why) {
    g_view.ask(question(why), [why](int i) {
        if (i < 0) return ask_about(why);  // Back answers nothing here
        if (i == 0) return want(Wish::Quit);
        try_again();
        wait_for_it();
    });
}

}  // namespace

void use(game::Game& game) { g_game = &game; }

bool wants() { return live::disc_lost(); }

void ask() {
    g_trying.valid() ? wait_for_it() : ask_about("");
}

void tick() {
    if (!g_trying.valid() || (!g_waits && g_view.asking())) return;
    if (!ready(g_trying)) {
        if (!g_slow && SDL_GetTicks() - g_since > kLong) g_slow = true, wait_for_it();
        return;
    }
    const std::string why = g_trying.get();
    const bool waits = std::exchange(g_waits, false);
    if (waits && why.empty()) g_view.dismiss();
    else if (live::disc_lost()) ask_about(why);
}

bool at_start(Stage& stage) {
    const auto over = [] { return windows::in_front() || (g_trying.valid() && ready(g_trying)); };
    for (std::string why; live::disc_lost() && !windows::in_front();) {
        const int pressed = stage.ask(question(why), [&] { return !over(); });
        if (pressed == Stage::kClosed || pressed == 0) return false;
        if (windows::in_front()) return true;
        if (pressed != 1 && !over()) continue;
        if (!g_trying.valid()) try_again();
        if (stage.wait(over, [] { return text("disc_trying"); }) == Stage::kClosed) return false;
        if (ready(g_trying)) why = g_trying.get();
    }
    return true;
}

}  // namespace desktop::lost_disc
