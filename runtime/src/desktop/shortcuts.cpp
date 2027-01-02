#include "shortcuts.h"

#include <utility>

#include "../audio_out.h"
#include "../states.h"
#include "../system/map_hold.h"
#include "../system/mods.h"
#include "../ui/texts.h"
#include "apart.h"
#include "browse.h"
#include "desktop.h"
#include "map_view.h"
#include "menu.h"
#include "menu_audio.h"
#include "overlay.h"
#include "pad_map.h"

namespace desktop::shortcuts {

using ui::text;

static Apart<bool> g_quick;  // whether there is a state to load
static bool g_told = false;  // that its drive takes long

void run(int function) {
    static bool silent = false;
    if (!windows::shown() || states::waits_at_start()) return;
    switch (function) {
    case pad_map::kSaveState: g_quick.drop(); states::save(states::kQuickSlot); break;
    case pad_map::kLoadState:
        g_quick.ask([] { return states::slot(states::kQuickSlot).used; });
        g_told = false;
        break;
    case pad_map::kMute:
        silent = !silent;
        audio::set_muted(silent);
        menu_audio::set_muted(silent);
        overlay::say(text(silent ? "sound_off" : "sound_on"));
        break;
    case pad_map::kFullscreen: windows::set_fullscreen(!windows::fullscreen()); break;
    case pad_map::kNextCharacter: mods::set_option("switch", mods::kNextCharacter); break;
    case pad_map::kNextPixl: mods::set_option("switch", mods::kNextPixl); break;
    case pad_map::kMap: map_view::press(); break;
    default: break;
    }
}

void tick() {
    if (!g_quick.waits()) return;
    if (menu::is_open() || map_hold::is_open()) return g_quick.drop();
    if (bool used = false; g_quick.done(used)) {
        if (used) states::load(states::kQuickSlot);
        else overlay::say(text("opt_quick_slot") + ": " + text("opt_slot_empty"));
    } else if (g_quick.waited() > std::chrono::milliseconds(browse::kGiveUp)) {  // it would come as a surprise by now
        g_quick.drop();
        overlay::say(text("state_not_loaded", {text("opt_quick_slot")}));
    } else if (g_quick.slow() && !std::exchange(g_told, true)) overlay::say(text("files_reading"));
}

}  // namespace desktop::shortcuts
