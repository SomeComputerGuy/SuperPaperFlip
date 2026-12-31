#include "shortcuts.h"

#include "../audio_out.h"
#include "../states.h"
#include "../system/mods.h"
#include "../ui/texts.h"
#include "desktop.h"
#include "menu_audio.h"
#include "overlay.h"
#include "pad_map.h"

namespace desktop::shortcuts {

using ui::text;

void run(int function) {
    static bool silent = false;
    if (!windows::shown() || states::waits_at_start()) return;
    switch (function) {
    case pad_map::kSaveState: states::save(states::kQuickSlot); break;
    case pad_map::kLoadState:
        if (states::slot(states::kQuickSlot).used) states::load(states::kQuickSlot);
        else overlay::say(text("opt_quick_slot") + ": " + text("opt_slot_empty"));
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
    default: break;
    }
}

}  // namespace desktop::shortcuts
