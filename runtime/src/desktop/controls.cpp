#include "controls.h"

#include <algorithm>
#include <deque>
#include <iterator>
#include <numbers>
#include <set>
#include <utility>

#include "../input/layout.h"
#include "../live.h"
#include "../redraw/buttons.h"
#include "../runtime.h"
#include "../ui/texts.h"
#include "options.h"

namespace desktop::controls {
namespace {

constexpr int kTriggerDown = 16384;
constexpr int kStickUsed = 16384;
constexpr Uint16 kNvidia = 0x0955;  // whose controllers SDL has no type for
constexpr float kStandardGravity = SDL_STANDARD_GRAVITY;

constexpr const char* kSetting = "buttons";

enum class Brand { None, Nintendo, PlayStation, Xbox, Letters };  // None: it is not known what is printed on its buttons

struct Open {
    SDL_Gamepad* sdl;
    SDL_JoystickID id;
    std::string key;  // of its setting
    bool one_stick;
    Brand brand;
    pad_map::Map map;
    std::set<int> down, ignored = {};  // ignored: held since before hold() ended
};

std::vector<Open> g_pads;
SDL_JoystickID g_last = 0;     // the controller used last
bool g_keys_used = false;      // the keyboard was used after it
bool g_held = false, g_options = false;
std::deque<Press> g_presses;
std::set<SDL_Scancode> g_ignored_keys;
SDL_JoystickID g_sensing = 0;  // the controller whose sensors are the Remote's
float g_felt[3] = {0, 1, 0};
Uint64 g_sensed = 0;           // nanoseconds

Open* find(SDL_JoystickID id) {
    const auto at = std::ranges::find(g_pads, id, &Open::id);
    return at == g_pads.end() ? nullptr : &*at;
}

Brand brand_of(SDL_Gamepad* p) {
    if (SDL_GetGamepadVendor(p) == kNvidia) return Brand::Letters;
    switch (SDL_GetGamepadType(p)) {
    case SDL_GAMEPAD_TYPE_UNKNOWN:
    case SDL_GAMEPAD_TYPE_STANDARD: return Brand::None;
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: return Brand::Xbox;
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5: return Brand::PlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return Brand::Nintendo;
    default: return Brand::Letters;
    }
}

std::string label(SDL_Gamepad* p, int button) {
    switch (SDL_GetGamepadButtonLabel(p, (SDL_GamepadButton)button)) {
    case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
    case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
    case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
    case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "\u2715";
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "\u25CB";
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "\u25A1";
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "\u25B3";
    default: return "";
    }
}

std::string mark_on(const Open* p, int button) {
    if (button == pad_map::kNone) return "\u2014";
    static constexpr const char* kFace[] = {"A", "B", "X", "Y"};  // south, east, west, north
    if (button <= SDL_GAMEPAD_BUTTON_NORTH) {
        const std::string printed = p ? label(p->sdl, button) : "";
        return printed.empty() ? kFace[button] : printed;
    }
    static constexpr struct { int button; const char *nintendo, *sony, *other; } kMarks[] = {
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "L", "L1", "LB"}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "R", "R1", "RB"}, {pad_map::kLeftTrigger, "ZL", "L2", "LT"}, {pad_map::kRightTrigger, "ZR", "R2", "RT"},
        {SDL_GAMEPAD_BUTTON_BACK, "\u2013", "Create", "Select"}, {SDL_GAMEPAD_BUTTON_START, "+", "Options", "Start"}, {SDL_GAMEPAD_BUTTON_LEFT_STICK, "L3", "L3", "L3"},
        {SDL_GAMEPAD_BUTTON_RIGHT_STICK, "R3", "R3", "R3"}, {SDL_GAMEPAD_BUTTON_DPAD_UP, "\u2191", "\u2191", "\u2191"}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, "\u2193", "\u2193", "\u2193"},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, "\u2190", "\u2190", "\u2190"}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "\u2192", "\u2192", "\u2192"}};
    const Brand brand = p ? p->brand : Brand::None;
    for (const auto& m : kMarks)
        if (m.button == button) return brand == Brand::Nintendo ? m.nintendo : brand == Brand::PlayStation ? m.sony : m.other;
    const char* name = SDL_GetGamepadStringForButton((SDL_GamepadButton)button);
    return name ? name : std::to_string(button);
}

// The game's texts show the buttons of the controller used last. The keyboard, and a controller whose letters are not known: its own.
void show_marks() {
    const Open* p = g_keys_used ? nullptr : find(g_last);
    if (!p || p->brand == Brand::None) return redraw::buttons::use({});
    const auto shown = [&](int function) { return p->map.code[function] == pad_map::kNone ? "" : mark_on(p, p->map.code[function]); };
    using Colours = redraw::buttons::Brand;
    redraw::buttons::use({shown(pad_map::kJump), shown(pad_map::kPixl), shown(p->map.code[pad_map::kFlip] != pad_map::kNone ? pad_map::kFlip : pad_map::kFlipToo),
                          p->brand == Brand::Xbox ? Colours::Xbox : p->brand == Brand::PlayStation ? Colours::PlayStation : Colours::Plain});
}

void use(SDL_JoystickID id) {
    const bool same = !g_keys_used && g_last == id;
    g_last = id, g_keys_used = false;
    if (!same) show_marks();
}

pad_map::Map kept(const Open* p) {
    const pad_map::Map usual = pad_map::usual(p && !p->one_stick);
    if (p)
        if (const auto own = pad_map::read(options::word(p->key))) return *own;
    return pad_map::read(options::word(kSetting)).value_or(usual);
}

void add(SDL_JoystickID id) {
    if (find(id)) return;
    SDL_Gamepad* sdl = SDL_OpenGamepad(id);
    if (!sdl) return;
    char guid[33];
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), guid, sizeof guid);
    Open p{sdl, id, std::string(kSetting) + "@" + guid, !SDL_GamepadHasAxis(sdl, SDL_GAMEPAD_AXIS_RIGHTX), brand_of(sdl), {}, {}};
    p.map = kept(&p);
    g_pads.push_back(std::move(p));
    for (SDL_SensorType s : {SDL_SENSOR_GYRO, SDL_SENSOR_ACCEL})
        if (SDL_GamepadHasSensor(sdl, s)) SDL_SetGamepadSensorEnabled(sdl, s, true);
    LOG("[input] controller: %s", SDL_GetGamepadName(sdl));
    use(id);
}

// Of all controllers together: a button counts if it is down on one of them, a stick as far as it is pushed most.
void send_pads() {
    if (g_held) return;
    input::Pad pad;
    const auto further = [](float& to, SDL_Gamepad* p, SDL_GamepadAxis axis) {
        const float v = std::max(SDL_GetGamepadAxis(p, axis) / 32767.0f, -1.0f);
        if (std::abs(v) > std::abs(to)) to = v;
    };
    for (const Open& p : g_pads) {
        for (const int button : p.down) {
            if (p.ignored.contains(button)) continue;
            const int function = p.map.function(button);
            pad.buttons |= pad_map::bits(function), pad.one_stick |= p.one_stick && function == pad_map::kPointer;
        }
        further(pad.lx, p.sdl, SDL_GAMEPAD_AXIS_LEFTX), further(pad.ly, p.sdl, SDL_GAMEPAD_AXIS_LEFTY), further(pad.rx, p.sdl, SDL_GAMEPAD_AXIS_RIGHTX), further(pad.ry, p.sdl, SDL_GAMEPAD_AXIS_RIGHTY);
    }
    live::controls().pad(pad);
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
    const int function = p->map.function(button);
    if (down && (button == SDL_GAMEPAD_BUTTON_GUIDE || function == pad_map::kOptions || function == pad_map::kOptionsToo)) g_options = true;
    send_pads();
}

void remove(SDL_JoystickID id) {
    std::erase_if(g_pads, [&](const Open& p) { return p.id == id && (SDL_CloseGamepad(p.sdl), true); });
    if (id == g_last) {
        g_last = g_pads.empty() ? 0 : g_pads.back().id;
        show_marks();
    }
    if (id == g_sensing) g_sensing = 0, g_sensed = 0, live::controls().no_motion();
    send_pads();
}

// Is it one of the game's keys?
bool plays(SDL_Scancode key, SDL_Keymod with) {
    if (key == SDL_SCANCODE_RETURN && with & SDL_KMOD_ALT) return false;
    return std::ranges::any_of(input::kKeyLayout, [&](const auto& k) { return k.key == key; });
}

void send_keys() {
    if (g_held) return;
    uint32_t buttons = 0;
    bool shake = false, point = false;
    const bool* down = SDL_GetKeyboardState(nullptr);
    const bool alt = SDL_GetModState() & SDL_KMOD_ALT;  // with Enter: the whole screen
    std::erase_if(g_ignored_keys, [&](SDL_Scancode key) { return !down[key]; });
    for (const auto& k : input::kKeyLayout)
        if (down[k.key] && !g_ignored_keys.contains((SDL_Scancode)k.key) && !(alt && k.key == SDL_SCANCODE_RETURN)) buttons |= k.action.buttons, shake |= k.action.shake, point |= k.action.point;
    live::controls().keys(buttons, shake, point);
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
    case SDL_EVENT_GAMEPAD_BUTTON_UP: return pressed(e.gbutton.which, e.gbutton.button, e.gbutton.down);
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
            return pressed(e.gaxis.which, e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? pad_map::kLeftTrigger : pad_map::kRightTrigger, e.gaxis.value > kTriggerDown);
        if (std::abs((int)e.gaxis.value) > kStickUsed) use(e.gaxis.which);
        return send_pads();
    case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: return sense(e.gsensor);
    case SDL_EVENT_KEY_DOWN:
        if (e.key.repeat || g_held) return;
        if (e.key.scancode == SDL_SCANCODE_ESCAPE) g_options = true;
        if (plays(e.key.scancode, e.key.mod) && !std::exchange(g_keys_used, true)) show_marks();
        [[fallthrough]];
    case SDL_EVENT_KEY_UP: return send_keys();
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (!g_held && e.button.button == SDL_BUTTON_LEFT) point(e.button.down, SDL_GetWindowFromID(e.button.windowID), e.button.x, e.button.y);
        return;
    case SDL_EVENT_MOUSE_MOTION:
        if (!g_held && e.motion.state & SDL_BUTTON_LMASK) point(true, SDL_GetWindowFromID(e.motion.windowID), e.motion.x, e.motion.y);
        return;
    default: return;
    }
}

bool connected() { return !g_pads.empty(); }

bool options_wanted() { return std::exchange(g_options, false); }

void hold(bool on) {
    g_held = on;
    g_options = false;
    g_presses.clear();
    if (on) {
        live::controls().pad({});
        live::controls().keys(0, false);
        live::point(false, 0, 0);
        g_sensed = 0;
        return;
    }
    for (Open& p : g_pads) p.ignored = p.down;
    const bool* down = SDL_GetKeyboardState(nullptr);
    for (const auto& k : input::kKeyLayout)
        if (down[k.key]) g_ignored_keys.insert((SDL_Scancode)k.key);
    send_pads();
    send_keys();
}

bool next(Press& press) {
    if (g_presses.empty()) return false;
    press = g_presses.front();
    g_presses.pop_front();
    return true;
}

std::string name() {
    const Open* p = find(g_last);
    const char* name = p ? SDL_GetGamepadName(p->sdl) : nullptr;
    return name ? name : "";
}

pad_map::Map map() { return kept(find(g_last)); }

pad_map::Map map_of(SDL_JoystickID pad) { return kept(find(pad)); }

pad_map::Map usual() {
    const Open* p = find(g_last);
    return pad_map::usual(p && !p->one_stick);
}

void keep(const pad_map::Map& map) {
    const Open* p = find(g_last);
    options::set(p ? p->key : kSetting, pad_map::write(map));
    for (Open& other : g_pads) other.map = kept(&other);
    show_marks();
}

std::vector<std::string> function_names() {
    std::vector<std::string> n = ui::text_list("pad_functions");
    n.resize(pad_map::kFunctions);
    n[pad_map::kFlipToo] = ui::text("pad_second", {n[pad_map::kFlip]});
    n[pad_map::kShakeToo] = ui::text("pad_second", {n[pad_map::kShake]});
    n[pad_map::kOptionsToo] = ui::text("pad_second", {n[pad_map::kOptions]});
    return n;
}

std::string mark(int function) {
    const Open* p = find(g_last);
    const int button = map().code[function];
    return button == pad_map::kNone && function == pad_map::kPointer && p && !p->one_stick ? ui::text("pad_right_stick") : mark_on(p, button);
}

}  // namespace desktop::controls
