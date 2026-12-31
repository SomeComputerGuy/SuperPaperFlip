#include "last_session.h"

#include <SDL3/SDL.h>

#include <string>
#include <utility>

#include "../runtime.h"
#include "../states.h"
#include "../ui/texts.h"
#include "menu.h"
#include "options.h"

namespace desktop::last_session {
namespace {

constexpr Uint64 kRunsFine = 20000;
constexpr const char *kSkip = "start_skip", *kTrying = "start_trying";  // by when the state was made

bool g_waiting = false, g_loading = false, g_left = false;
Uint64 g_loaded = 0;
std::string g_made;
unsigned g_result = 0;

void runs_fine() {
    g_loaded = 0;
    options::set(kTrying, "");
}

}  // namespace

void prepare() {
    if (!options::in_use("leave_state", 0)) return;
    g_waiting = true;
    states::hold_start(true);
}

void tick() {
    if (g_loaded && SDL_GetTicks() - g_loaded > kRunsFine) runs_fine();
    if (const states::Last r = states::last_result(); g_loading && r.number != g_result) {
        g_loading = false;
        if (r.result == states::Result::Loaded) g_loaded = SDL_GetTicks();
        else if (r.result == states::Result::NotLoaded) {
            options::set(kSkip, g_made);
            runs_fine();
        }
    }
    if (!g_waiting || !states::waits_at_start()) return;
    g_waiting = false;
    const int slot = states::newest();
    g_made = std::to_string(slot ? states::slot(slot).created : 0);
    if (!slot || g_made == options::word(kSkip)) return states::hold_start(false);
    // one that ended the program at once is not tried again
    if (g_made == options::word(kTrying)) {
        options::set(kSkip, g_made);
        options::set(kTrying, "");
        menu::tell(ui::text("start_last_unusable"));
        return states::hold_start(false);
    }
    options::set(kTrying, g_made);
    g_loading = true;
    g_result = states::last_result().number;
    LOG("[states] going on from slot %d", slot);
    states::load(slot);
}

void leave() {
    if (std::exchange(g_left, true)) return;
    closed_at_start();
    if (options::in_use("leave_state", 0)) states::save_on_leave();
}

void stay() { g_left = false; }

void closed_at_start() {
    if (g_loading || g_loaded) runs_fine();
}

}  // namespace desktop::last_session
