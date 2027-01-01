#include "controls.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <mutex>
#include <numbers>
#include <set>
#include <thread>
#include <utility>
#include <vector>

#include "../input/controls.h"
#include "../live.h"
#include "../platform.h"
#include "../redraw/buttons.h"
#include "../runtime.h"
#include "../ui/texts.h"
#include "options.h"
#include "shortcuts.h"
#include "steam_overlay.h"
#include "teach.h"

namespace desktop::controls {
namespace {

using button_names::Pad;
using pad_map::Map, pad_map::Push, pad_map::Sticks;

constexpr int kTriggerDown = 16384;
constexpr float kStickUsed = 0.5f, kStickLetGo = 0.4f;
constexpr Uint64 kNotch = 50;
constexpr size_t kNotches = 3;
constexpr Uint16 kMotors[] = {0x4000, 0x9000, 0xFFFF};  // weak, normal, strong
constexpr Uint32 kMotorRuns = 10000, kTest = 600;  // at most, if nobody stops it
constexpr float kStandardGravity = SDL_STANDARD_GRAVITY;

constexpr const char *kButtons = "buttons", *kSticks = "sticks", *kKeys = "keys", *kAsked = "pad_asked";

struct Open {
    SDL_Gamepad* sdl;
    Pad about;
    Map map;
    Sticks sticks;
    std::set<int> down, ignored = {};  // ignored: held since before hold() ended
    bool used[2] = {};                 // each stick, until it is let go
};

std::vector<Open> g_pads;
SDL_JoystickID g_last = 0;     // the controller used last
bool g_keys_used = false;      // the keyboard or the mouse was used after it
bool g_held = false, g_options = false;
std::deque<Press> g_presses;
Map g_keys = pad_map::usual_keys();
std::set<int> g_ignored_keys;
std::set<int> g_mouse;         // its buttons that are down, and the wheel for a moment at each notch
std::deque<int> g_wheel;       // notches still to be pressed; the first one is down until g_notch_until
Uint64 g_notch_until = 0;
SDL_JoystickID g_sensing = 0;  // the controller whose sensors are the Remote's
float g_felt[3] = {0, 1, 0};
Uint64 g_sensed = 0;           // nanoseconds
SDL_JoystickID g_new = 0, g_unknown = 0;
std::set<std::string> g_offered;  // the question about each controller comes once while the app runs
bool g_lost = false;

std::mutex g_motor_mutex;        // for these:
SDL_Gamepad* g_motor = nullptr;  // that runs for the game, null: none now
bool g_motor_on = false;         // as the game says
Uint16 g_strength = 0;

Open* find(SDL_JoystickID id) {
    const auto at = std::ranges::find_if(g_pads, [id](const Open& p) { return p.about.id == id; });
    return at == g_pads.end() ? nullptr : &*at;
}

std::string setting(const char* name, const Pad& pad) { return pad.key.empty() ? name : std::string(name) + "@" + pad.key; }


void use(SDL_JoystickID id) {
    const bool same = !g_keys_used && g_last == id;
    g_last = id, g_keys_used = false;
    if (!same) show_marks();
}

void use_keys() {
    if (!std::exchange(g_keys_used, true)) show_marks();
}

void add(SDL_JoystickID id) {
    if (find(id)) return;
    SDL_Gamepad* sdl = SDL_OpenGamepad(id);
    if (!sdl) return;
    const Pad about = button_names::describe(sdl);
    g_pads.push_back({sdl, about, map(about), sticks(about), {}});
    for (SDL_SensorType s : {SDL_SENSOR_GYRO, SDL_SENSOR_ACCEL})
        if (SDL_GamepadHasSensor(sdl, s)) SDL_SetGamepadSensorEnabled(sdl, s, true);
    LOG("[input] controller: %s", about.name.c_str());
    g_lost = false;
    use(id);
}

Push pushed(SDL_Gamepad* p, bool right) {
    const auto axis = [&](SDL_GamepadAxis a) { return std::max(SDL_GetGamepadAxis(p, a) / 32767.0f, -1.0f); };
    return {axis(right ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX), axis(right ? SDL_GAMEPAD_AXIS_RIGHTY : SDL_GAMEPAD_AXIS_LEFTY)};
}

bool key_down(int code) {
    if (code == pad_map::kNone || g_ignored_keys.contains(code)) return false;
    if (code >= pad_map::kMouse) return g_mouse.contains(code);
    return SDL_GetKeyboardState(nullptr)[code] && !(code == SDL_SCANCODE_RETURN && SDL_GetModState() & SDL_KMOD_ALT);  // with Enter: the whole screen
}

// Of all controllers and the keyboard together: a function counts if one of them does it, a stick as far as it is pushed most.
void send() {
    if (g_held) return;
    if (steam_overlay::open()) return live::controls().pad({}), live::controls().keys(0, false);
    std::erase_if(g_ignored_keys, [](int key) { return !SDL_GetKeyboardState(nullptr)[key]; });
    input::Pad pad;
    bool does[pad_map::kFunctions] = {};
    const auto further = [](float& x, float& y, Push p) {
        if (std::hypot(p.x, p.y) > std::hypot(x, y)) x = p.x, y = p.y;
    };
    for (const Open& p : g_pads) {
        for (const int button : p.down) {
            const int function = p.ignored.contains(button) ? pad_map::kNone : p.map.function(button);
            if (function == pad_map::kNone) continue;
            does[function] = true, pad.one_stick |= p.about.one_stick && function == pad_map::kPointer;
        }
        further(pad.lx, pad.ly, pad_map::scaled(pushed(p.sdl, false), p.sticks.left));
        further(pad.rx, pad.ry, pad_map::scaled(pushed(p.sdl, true), p.sticks.right));
    }
    for (int f = 0; f < pad_map::kFunctions; f++) {
        bool held = key_down(g_keys.code[f]);
        for (const int more : pad_map::more_keys(g_keys, f)) held |= key_down(more);
        does[f] |= held, pad.keys |= held && f == pad_map::kPointer;
        if (does[f]) pad.buttons |= pad_map::bits(f);
    }
    const auto way = [&](int minus, int plus) { return (float)does[plus] - (float)does[minus]; };
    further(pad.rx, pad.ry, pad_map::scaled({way(pad_map::kPointLeft, pad_map::kPointRight), way(pad_map::kPointUp, pad_map::kPointDown)}, {}));
    live::controls().pad(pad);
    live::controls().keys(g_keys.function(SDL_SCANCODE_U) == pad_map::kNone && key_down(SDL_SCANCODE_U) ? input::kB : 0, false);  // the Remote's B, for which the game has no use
}

void does_now(int function) {
    if (function == pad_map::kOptions || function == pad_map::kOptionsToo) g_options = true;
    else if (function != pad_map::kNone && pad_map::of_the_app(function)) shortcuts::run(function);
}

bool is_new(const Pad& pad) {
    return !options::number(setting(kAsked, pad), 0) && options::word(setting(kButtons, pad)).empty() && !g_offered.contains(pad.key);
}

void pressed(SDL_JoystickID id, int button, bool down) {
    Open* const p = find(id);
    if (!p || p->down.contains(button) == down) return;
    if (down) {
        p->down.insert(button);
        use(id);
    } else {
        p->down.erase(button);
        p->ignored.erase(button);
    }
    if (g_held) return g_presses.push_back({id, button, down});
    if (down && is_new(p->about)) {
        g_new = id;
        p->ignored.insert(button);
        return;
    }
    if (down && button == SDL_GAMEPAD_BUTTON_GUIDE) g_options = true;
    else if (down) does_now(p->map.function(button));
    send();
}

void turn_motor(bool on) { SDL_RumbleGamepad(g_motor, on ? g_strength : 0, on ? g_strength : 0, on ? kMotorRuns : 0); }

// The game's motor runs on this one from now on.
void use_motor(SDL_Gamepad* pad) {
    const Uint16 strength = kMotors[rumble_strength()];
    const std::lock_guard<std::mutex> lock(g_motor_mutex);
    g_strength = strength;
    if (g_motor == pad) return;
    if (g_motor && g_motor_on) turn_motor(false);
    g_motor = pad;
    if (g_motor && g_motor_on) turn_motor(true);
}

// On a thread of its own: the loop of the windows sleeps longer than the shortest pulses last.
void follow_motor() {
    platform::set_thread_name("rumble");
    for (uint32_t known = 0;;) {
        known = live::wait_for_news(known);
        const std::lock_guard<std::mutex> lock(g_motor_mutex);
        if (const bool on = known & live::kRumbles; on != std::exchange(g_motor_on, on) && g_motor) turn_motor(on);
    }
}

void remove(SDL_JoystickID id) {
    use_motor(nullptr);  // tick() finds the next one
    std::erase_if(g_pads, [&](const Open& p) { return p.about.id == id && (SDL_CloseGamepad(p.sdl), true); });
    if (id == g_last) {
        g_lost = !g_keys_used && g_pads.empty();
        g_last = g_pads.empty() ? 0 : g_pads.back().about.id;
        show_marks();
    }
    if (id == g_sensing) g_sensing = 0, g_sensed = 0, live::controls().no_motion();
    send();
}

void key_pressed(int code, bool alt) {
    if (code == SDL_SCANCODE_ESCAPE) g_options = true;
    const int function = alt && code == SDL_SCANCODE_RETURN ? pad_map::kNone : function_of_key(code);
    if (function == pad_map::kNone) return;
    use_keys();
    does_now(function);
}

void mouse(int code, bool down) {
    if (!down) g_mouse.erase(code);
    else if (g_mouse.insert(code).second) key_pressed(code, false);
}

void next_notch(Uint64 now) {
    if (g_wheel.empty() || now < g_notch_until) return;
    const int code = g_wheel.front();
    if (g_mouse.contains(code)) {
        mouse(code, false);
        g_wheel.pop_front();
    } else mouse(code, true);
    g_notch_until = now + kNotch;
    send();
}

void drop_mouse() {
    g_mouse.clear();
    g_wheel.clear();
}

void sense(const SDL_GamepadSensorEvent& e) {
    if (g_held) return;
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
    g_keys = keys();
    int n = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
        for (int i = 0; i < n; i++) add(ids[i]);
        SDL_free(ids);
    }
    teach::open();
    std::thread(follow_motor).detach();
}

void end() { use_motor(nullptr); }

void event(const SDL_Event& e) {
    if (teach::event(e, !g_held && !steam_overlay::open())) g_unknown = e.jbutton.which;
    switch (e.type) {
    case SDL_EVENT_GAMEPAD_ADDED: return add(e.gdevice.which);
    case SDL_EVENT_GAMEPAD_REMOVED: return remove(e.gdevice.which);
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: return pressed(e.gbutton.which, e.gbutton.button, e.gbutton.down);
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
            return pressed(e.gaxis.which, e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? pad_map::kLeftTrigger : pad_map::kRightTrigger, e.gaxis.value > kTriggerDown);
        if (Open* p = find(e.gaxis.which)) {
            const bool right = e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHTX || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHTY;
            const Push s = pushed(p->sdl, right);
            const bool was = p->used[right];
            p->used[right] = std::hypot(s.x, s.y) > (was ? kStickLetGo : kStickUsed);
            if (p->used[right] && !was) use(e.gaxis.which);
        }
        return send();
    }
    case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: return sense(e.gsensor);
    case SDL_EVENT_KEY_DOWN:
        if (e.key.repeat || g_held) return;
        key_pressed(e.key.scancode, e.key.mod & SDL_KMOD_ALT);
        return send();
    case SDL_EVENT_KEY_UP: return send();
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (g_held) return;
        if (e.button.button == SDL_BUTTON_LEFT) return point(e.button.down, SDL_GetWindowFromID(e.button.windowID), e.button.x, e.button.y);
        if (const int code = pad_map::kMouse + e.button.button; !e.button.down || g_keys.function(code) != pad_map::kNone) mouse(code, e.button.down);
        return send();
    case SDL_EVENT_MOUSE_WHEEL:
        if (const int code = g_held ? pad_map::kNone : wheel_code(e.wheel); g_keys.function(code) != pad_map::kNone && g_wheel.size() < kNotches) g_wheel.push_back(code);
        return next_notch(SDL_GetTicks());
    case SDL_EVENT_MOUSE_MOTION:
        if (!g_held && e.motion.state & SDL_BUTTON_LMASK) point(true, SDL_GetWindowFromID(e.motion.windowID), e.motion.x, e.motion.y);
        return;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        drop_mouse();
        return send();
    default: return;
    }
}

void tick() {
    static bool steam = false;
    if (steam_overlay::open() != steam) steam = !steam, send();
    next_notch(SDL_GetTicks());
    const Open* p = !g_held && !g_keys_used && options::number("rumble", 1) ? find(g_last) : nullptr;
    use_motor(p ? p->sdl : nullptr);
}

int rumble_strength() { return std::clamp(options::number("rumble_strength", 1), 0, 2); }

bool can_rumble() {
    const Open* p = find(g_last);
    return p && SDL_GetBooleanProperty(SDL_GetGamepadProperties(p->sdl), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
}

void test_rumble() {
    const Uint16 strength = kMotors[rumble_strength()];
    if (const Open* p = find(g_last)) SDL_RumbleGamepad(p->sdl, strength, strength, kTest);
}

bool take_new(Pad& pad) {
    const Open* p = find(std::exchange(g_new, 0));
    if (p) pad = p->about, g_offered.insert(pad.key);
    return p;
}

SDL_JoystickID take_unknown() { return std::exchange(g_unknown, 0); }

void taught(SDL_JoystickID id) {
    remove(id);
    add(id);
    g_lost = false;
}

Pad about(SDL_JoystickID id) {
    const Open* p = find(id);
    return p ? p->about : Pad{};
}

bool take_lost() { return std::exchange(g_lost, false); }
bool connected() { return !g_pads.empty(); }
void set_asked(const Pad& pad) { options::set(setting(kAsked, pad).c_str(), 1); }

bool options_wanted() { return std::exchange(g_options, false); }

void hold(bool on) {
    g_held = on;
    g_options = false;
    g_presses.clear();
    drop_mouse();
    if (on) {
        use_motor(nullptr);
        live::controls().pad({});
        live::controls().keys(0, false);
        live::point(false, 0, 0);
        g_sensed = 0;
        return;
    }
    for (Open& p : g_pads) p.ignored = p.down;
    const bool* down = SDL_GetKeyboardState(nullptr);
    for (int key = 0; key < SDL_SCANCODE_COUNT; key++)
        if (down[key]) g_ignored_keys.insert(key);
    send();
}

bool next(Press& press) {
    if (g_presses.empty()) return false;
    press = g_presses.front();
    g_presses.pop_front();
    return true;
}

Pad last() {
    const Open* p = find(g_last);
    return p ? p->about : Pad{};
}

Map map(const Pad& pad) {
    if (!pad.key.empty())
        if (const auto own = pad_map::read(options::word(setting(kButtons, pad)))) return *own;
    return pad_map::read(options::word(kButtons)).value_or(button_names::usual(pad));
}

Map map_of(SDL_JoystickID id) {
    const Open* p = find(id);
    return map(p ? p->about : Pad{});
}

Choosing in_menu(const Pad& pad) {
    const Map m = map(pad);
    return pad_map::selects(m, SDL_GAMEPAD_BUTTON_SOUTH) ? Choosing{SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST} : Choosing{SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH};
}

Choosing at_start(const Pad& pad) {
    const bool set = pad.face[1] == SDL_GAMEPAD_BUTTON_LABEL_A || options::number(setting(kAsked, pad), 0) || !options::word(setting(kButtons, pad)).empty();
    return set ? in_menu(pad) : Choosing{SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST};
}

std::string choosing_hint(const Pad& pad, const Choosing& b) {
    return pad.key.empty() ? "" : ui::text("pick_buttons", {button_names::mark(pad, b.choose), button_names::mark(pad, b.back)});
}

// The game's texts show the buttons of the controller used last. The keyboard, and a controller whose letters are not known: its own.
void show_marks() {
    const int chosen = options::number("button_pictures", 0);
    const Open* p = find(g_last);
    if (chosen == 1 || (chosen < 1 && (g_keys_used || !p || !p->about.known))) return redraw::buttons::use({});
    const Pad about = chosen < 1 ? p->about : button_names::like((button_names::Style)std::min(chosen - 2, 2));
    const Map of = map(p ? p->about : Pad{});
    const auto shown = [&](int function) { return button_names::short_mark(about, of.code[function]); };
    using Colours = redraw::buttons::Brand;
    const bool xbox = about.type == SDL_GAMEPAD_TYPE_XBOX360 || about.type == SDL_GAMEPAD_TYPE_XBOXONE;
    redraw::buttons::use({shown(pad_map::kJump), shown(pad_map::kPixl), shown(of.code[pad_map::kFlip] != pad_map::kNone ? pad_map::kFlip : pad_map::kFlipToo),
                          xbox ? Colours::Xbox : button_names::is_sony(about) ? Colours::PlayStation : Colours::Plain});
}

void keep(const Pad& pad, const Map& to) {
    options::set(setting(kButtons, pad), pad_map::write(to));
    for (Open& p : g_pads) p.map = map(p.about);
    show_marks();
}

Sticks sticks(const Pad& pad) {
    const std::string own = pad.key.empty() ? "" : options::word(setting(kSticks, pad));
    return pad_map::read_sticks(own.empty() ? options::word(kSticks) : own);
}

void keep(const Pad& pad, const Sticks& to) {
    options::set(setting(kSticks, pad), pad_map::write(to));
    for (Open& p : g_pads) p.sticks = sticks(p.about);
}

Push stick(SDL_JoystickID id, bool right) {
    const Open* p = find(id);
    return p ? pushed(p->sdl, right) : Push{};
}

Map keys() { return pad_map::read(options::word(kKeys), true).value_or(pad_map::usual_keys()); }

void keep_keys(const Map& map) {
    options::set(kKeys, pad_map::write(map));
    g_keys = keys();
}

int function_of_key(int code) {
    for (int f = 0; f < pad_map::kFunctions; f++)
        if (std::ranges::count(pad_map::more_keys(g_keys, f), code)) return f;
    return g_keys.function(code);
}

int wheel_code(const SDL_MouseWheelEvent& wheel) {
    const int way = wheel.integer_y * (wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
    return way > 0 ? pad_map::kWheelUp : way < 0 ? pad_map::kWheelDown : pad_map::kNone;
}

std::string in_use(int function) {
    const Open* p = g_keys_used ? nullptr : find(g_last);
    const int code = p ? p->map.code[function] : g_keys.code[function];
    if (code == pad_map::kNone || (p && button_names::short_mark(p->about, code).empty())) return "";
    return p ? button_names::mark(p->about, code) : button_names::key(code);
}

std::string settings_in_use() {
    for (const int f : {pad_map::kOptions, pad_map::kOptionsToo})
        if (const std::string name = in_use(f); !name.empty()) return name;
    return "Esc";
}

}  // namespace desktop::controls
