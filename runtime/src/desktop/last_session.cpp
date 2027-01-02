#include "last_session.h"

#include <SDL3/SDL.h>

#include <string>
#include <utility>

#include "../runtime.h"
#include "../states.h"
#include "../ui/texts.h"
#include "apart.h"
#include "browse.h"
#include "menu.h"
#include "options.h"

namespace desktop::last_session {
namespace {

constexpr Uint64 kRunsFine = 20000, kReadLongest = 30000;
constexpr const char *kSkip = "start_skip", *kTrying = "start_trying";  // by when the state was made

bool g_waiting = false, g_loading = false, g_left = false;
Uint64 g_loaded = 0, g_asked = 0;
std::string g_made;
unsigned g_result = 0;

struct Newest {
    int slot = 0;
    uint64_t created = 0;
};
Apart<Newest> g_newest;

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
    if (g_loading && states::reads() && SDL_GetTicks() - g_asked > kReadLongest) {  // it is not the state's fault, so the next start tries it again
        LOG("[states] the drive of the last state does not answer");
        g_loading = false;
        runs_fine();
        menu::tell(ui::text("start_last_unusable"));
        return states::hold_start(false);
    }
    if (!g_waiting || !states::waits_at_start()) return;
    if (!g_newest.waits()) g_newest.ask([] {
        const int slot = states::newest();
        return Newest{slot, slot ? states::slot(slot).created : 0};
    });
    Newest newest;
    if (!g_newest.done(newest)) {
        if (g_newest.waited() < std::chrono::milliseconds(browse::kGiveUp)) return;
        LOG("[states] their drive does not answer");
        g_newest.drop();
        g_waiting = false;
        menu::tell(ui::text("start_last_unusable"));
        return states::hold_start(false);
    }
    g_waiting = false;
    const int slot = newest.slot;
    g_made = std::to_string(newest.created);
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
    g_asked = SDL_GetTicks();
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
