#pragma once
#include <SDL3/SDL_events.h>

#include <cstdint>

// gamescope tells on the root window of its X server which program the controller and the display are for
namespace desktop::steam_overlay {

void start();
bool open();
// What the controller does while Steam has it; false: nobody is to hear of it. It lets go all the same, or something would stay pressed
inline bool passes(SDL_Event& e) {
    if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) e.gaxis.value = 0;
    return e.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.type != SDL_EVENT_GAMEPAD_SENSOR_UPDATE;
}
bool game_mode();  // gamescope alone shows our window, so nobody would see a window of the system

struct Focus {
    bool gamescope = false;
    uint32_t app = 0;
    uint32_t app_gfx = 0;
};
constexpr bool steam_has_input(const Focus& f) {
    constexpr uint32_t kSteamAppId = 769;
    if (!f.gamescope || (f.app == 0 && f.app_gfx == 0)) return false;
    if (f.app == kSteamAppId) return true;
    return f.app_gfx != 0 && f.app != f.app_gfx;
}

}  // namespace desktop::steam_overlay
