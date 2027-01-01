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
bool g_slow = false;   // it has taken so long that the player may quit instead

std::future<std::string> try_again() {
    return on_thread([game = g_game] {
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
        g_trying = try_again();
        g_since = SDL_GetTicks();
        g_slow = false;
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
    if (!g_trying.valid()) return;
    if (!ready(g_trying)) {
        if (!g_slow && SDL_GetTicks() - g_since > kLong) g_slow = true, wait_for_it();
        return;
    }
    const std::string why = g_trying.get();
    if (why.empty()) g_view.dismiss();
    else ask_about(why);
}

bool at_start(Stage& stage) {
    for (std::string why; live::disc_lost();) {
        if (const int pressed = stage.ask(question(why)); pressed == Stage::kClosed || pressed == 0) return false;
        else if (pressed != 1) continue;
        auto trying = try_again();
        const int waited = stage.wait([&] { return ready(trying); }, [] { return text("disc_trying"); });
        if (waited == Stage::kClosed) return false;
        if (waited == 0) why = trying.get();
    }
    return true;
}

}  // namespace desktop::lost_disc
