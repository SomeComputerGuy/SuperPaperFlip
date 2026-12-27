// Gamepads, keyboard and mouse, handed to the game's Remote (input/controls.h; what each does: input/layout.h).
#include <SDL3/SDL.h>

#include <algorithm>
#include <numbers>
#include <vector>

#include "../input/layout.h"
#include "../live.h"
#include "../runtime.h"
#include "../vk/vk_window.h"
#include "desktop.h"

namespace desktop::controls {
namespace {

constexpr int kTriggerDown = 16384;
constexpr float kStandardGravity = SDL_STANDARD_GRAVITY;

constexpr struct { SDL_GamepadButton sdl; input::PadButton button; } kButtons[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, input::kSouth}, {SDL_GAMEPAD_BUTTON_EAST, input::kEast}, {SDL_GAMEPAD_BUTTON_WEST, input::kWest}, {SDL_GAMEPAD_BUTTON_NORTH, input::kNorth},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, input::kPadUp}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, input::kPadDown}, {SDL_GAMEPAD_BUTTON_DPAD_LEFT, input::kPadLeft}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, input::kPadRight},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, input::kShoulderLeft}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, input::kShoulderRight}, {SDL_GAMEPAD_BUTTON_START, input::kStart}, {SDL_GAMEPAD_BUTTON_BACK, input::kSelect}};

std::vector<SDL_Gamepad*> g_pads;
SDL_JoystickID g_sensing = 0;  // the controller whose sensors are the Remote's
float g_felt[3] = {0, 1, 0};
Uint64 g_sensed = 0;           // nanoseconds

void add(SDL_JoystickID id) {
    if (std::any_of(g_pads.begin(), g_pads.end(), [&](SDL_Gamepad* p) { return SDL_GetGamepadID(p) == id; })) return;
    SDL_Gamepad* p = SDL_OpenGamepad(id);
    if (!p) return;
    g_pads.push_back(p);
    for (SDL_SensorType s : {SDL_SENSOR_GYRO, SDL_SENSOR_ACCEL})
        if (SDL_GamepadHasSensor(p, s)) SDL_SetGamepadSensorEnabled(p, s, true);
    LOG("[input] controller: %s", SDL_GetGamepadName(p));
}

// Of all controllers together: a button counts if it is down on one of them, a stick as far as it is pushed most.
void send_pads() {
    input::Pad pad;
    const auto further = [](float& to, SDL_Gamepad* p, SDL_GamepadAxis axis) {
        const float v = std::max(SDL_GetGamepadAxis(p, axis) / 32767.0f, -1.0f);
        if (std::abs(v) > std::abs(to)) to = v;
    };
    for (SDL_Gamepad* p : g_pads) {
        const bool one_stick = !SDL_GamepadHasAxis(p, SDL_GAMEPAD_AXIS_RIGHTX);
        for (const auto& b : kButtons) {
            if (!SDL_GetGamepadButton(p, b.sdl) || (b.button == input::kShoulderLeft && !one_stick)) continue;
            pad.buttons |= b.button, pad.one_stick |= one_stick;
        }
        if (SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > kTriggerDown) pad.buttons |= input::kTriggerLeft;
        if (SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kTriggerDown) pad.buttons |= input::kTriggerRight;
        further(pad.lx, p, SDL_GAMEPAD_AXIS_LEFTX), further(pad.ly, p, SDL_GAMEPAD_AXIS_LEFTY), further(pad.rx, p, SDL_GAMEPAD_AXIS_RIGHTX), further(pad.ry, p, SDL_GAMEPAD_AXIS_RIGHTY);
    }
    live::controls().pad(pad);
}

void remove(SDL_JoystickID id) {
    std::erase_if(g_pads, [&](SDL_Gamepad* p) { return SDL_GetGamepadID(p) == id && (SDL_CloseGamepad(p), true); });
    if (id == g_sensing) g_sensing = 0, g_sensed = 0, live::controls().no_motion();
    send_pads();
}

void send_keys() {
    uint32_t buttons = 0;
    bool shake = false, point = false;
    const bool* down = SDL_GetKeyboardState(nullptr);
    const bool alt = SDL_GetModState() & SDL_KMOD_ALT;  // with Enter: the whole screen
    for (const auto& k : input::kKeyLayout)
        if (down[k.key] && !(alt && k.key == SDL_SCANCODE_RETURN)) buttons |= k.action.buttons, shake |= k.action.shake, point |= k.action.point;
    live::controls().keys(buttons, shake, point);
}

void sense(const SDL_GamepadSensorEvent& e) {
    if (e.sensor == SDL_SENSOR_ACCEL) {
        if (!g_sensing || g_sensing == e.which) for (int i = 0; i < 3; i++) g_felt[i] = e.data[i] / kStandardGravity;
        return;
    }
    if (e.sensor != SDL_SENSOR_GYRO || (g_sensing && g_sensing != e.which)) return;
    g_sensing = e.which;
    float turning[3];
    for (int i = 0; i < 3; i++) turning[i] = e.data[i] * 180 / std::numbers::pi_v<float>;
    if (g_sensed && e.sensor_timestamp > g_sensed) live::controls().motion(turning, g_felt, std::min((float)(e.sensor_timestamp - g_sensed) / 1e9f, 0.1f));
    g_sensed = e.sensor_timestamp;
}

void point(bool down, SDL_Window* window, float x, float y) {
    int w = 0, h = 0;
    SDL_GetWindowSize(window, &w, &h);
    if (w > 0 && h > 0) live::point(down, x / w, y / h);
}

}  // namespace

void init() {
    int n = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
        for (int i = 0; i < n; i++) add(ids[i]);
        SDL_free(ids);
    }
}

void event(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_GAMEPAD_ADDED: return add(e.gdevice.which);
    case SDL_EVENT_GAMEPAD_REMOVED: return remove(e.gdevice.which);
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: return send_pads();
    case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: return sense(e.gsensor);
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: return e.key.repeat ? void() : send_keys();
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.button == SDL_BUTTON_LEFT) point(e.button.down, SDL_GetWindowFromID(e.button.windowID), e.button.x, e.button.y);
        return;
    case SDL_EVENT_MOUSE_MOTION:
        if (e.motion.state & SDL_BUTTON_LMASK) point(true, SDL_GetWindowFromID(e.motion.windowID), e.motion.x, e.motion.y);
        return;
    default: return;
    }
}

}  // namespace desktop::controls
