// The controllers of the options (desktop/controls.cpp) with SDL's virtual ones, in a loop as that of the app.
#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <map>
#include <string>
#include <thread>

#include "desktop/controls.h"
#include "desktop/options.h"
#include "desktop/shortcuts.h"
#include "desktop/steam_overlay.h"
#include "desktop/teach.h"
#include "input/controls.h"
#include "live.h"
#include "platform.h"
#include "recomp_table.h"
#include "redraw/buttons.h"
#include "runtime.h"
#include "ui/texts.h"

// ---- what they need of the app

static std::map<std::string, std::string> g_options;
static std::atomic<uint32_t> g_news{0};
extern bool g_steam_open;  // browse_test.cpp

namespace desktop::options {
int number(const std::string& name, int otherwise) { return g_options.contains(name) ? std::stoi(g_options[name]) : otherwise; }
std::string word(const std::string& name, const std::string& otherwise) { return g_options.contains(name) ? g_options[name] : otherwise; }
bool set(const std::string& name, const std::string& value) {
    g_options[name] = value;
    return true;
}
bool set(const std::string& name, int value) { return set(name, std::to_string(value)); }
std::map<std::string, std::string> all_of(const std::string& start) {
    std::map<std::string, std::string> all;
    for (const auto& [name, value] : g_options)
        if (name.starts_with(start)) all[name] = value;
    return all;
}
}  // namespace desktop::options

static int g_ran = desktop::pad_map::kNone;
namespace desktop::shortcuts { void run(int function) { g_ran = function; } }
namespace desktop::windows { SDL_Window* game() { return nullptr; } }
static redraw::buttons::Marks g_marks;
namespace redraw::buttons { void use(const Marks& m) { g_marks = m; } }

namespace live {
input::Controls& controls() {
    static input::Controls all;
    return all;
}
void point(bool, float, float) {}
uint32_t news() { return g_news; }
uint32_t wait_for_news(uint32_t known) {
    g_news.wait(known);
    return g_news;
}
}  // namespace live

#ifndef _WIN32  // there it comes with the platform file
namespace platform { void set_thread_name(const char*) {} }
#else  // no code of a game in this program
const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;
#endif
void log_msg(const char*, ...) {}

// ---- the test

namespace {

using namespace desktop;
using namespace std::chrono_literals;

std::atomic<int> g_started{0}, g_stopped{0};

bool rumble(void*, Uint16 low, Uint16) {
    (low ? g_started : g_stopped)++;
    return true;
}

SDL_JoystickID plug(Uint16 vendor, Uint16 product, const char* name = "Test", int axes = SDL_GAMEPAD_AXIS_COUNT) {
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.vendor_id = vendor, d.product_id = product;
    d.naxes = (Uint16)axes, d.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
    d.name = name;
    d.Rumble = rumble;
    return SDL_AttachVirtualJoystick(&d);
}

void loop(std::chrono::milliseconds time) {
    for (const auto until = std::chrono::steady_clock::now() + time; std::chrono::steady_clock::now() < until;) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 5))
            do controls::turn(e), controls::event(e);
            while (SDL_PollEvent(&e));
        controls::tick();
    }
}

void press(SDL_JoystickID id, int button) {
    SDL_Joystick* j = SDL_GetJoystickFromID(id);
    for (const bool down : {true, false}) {
        SDL_SetJoystickVirtualButton(j, button, down);
        loop(60ms);
    }
}

std::string key_of(SDL_JoystickID id) {
    char guid[33];
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, sizeof guid);
    return guid;
}

// A stick of an old kind: ten buttons and one hat in an order of its own, two axes; SDL has no table for it
void lesson(void (*check)(bool ok, const char* what)) {
    constexpr int kButtons[] = {2, 1, 3, 0, 4, 5, 6, 7, 8, 9};  // bottom, right, left, top, L1, R1, L2, R2, Select, Start
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_UNKNOWN;
    d.vendor_id = 0x0079, d.product_id = 0xFFF6;
    d.naxes = 2, d.nbuttons = 10, d.nhats = 1;
    d.name = "Old, one";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    loop(100ms);
    SDL_Joystick* j = SDL_GetJoystickFromID(id);
    if (!j) return check(false, "a controller that SDL does not know is opened");
    check(!SDL_IsGamepad(id), "one without a table is no gamepad for SDL");
    press(id, 0);
    check(controls::take_unknown() == id, "it is asked about at its first button");
    press(id, 0);
    check(!controls::take_unknown(), "once");
    controls::hold(true);
    teach::Lesson learns(id);
    learns.tick();
    const auto let_go = [&] { return loop(20ms), learns.tick(); };
    bool steps = true;
    const auto tap = [&](int button) {
        SDL_SetJoystickVirtualButton(j, button, true), loop(20ms);
        steps &= !learns.tick();
        SDL_SetJoystickVirtualButton(j, button, false);
        steps &= let_go();
    };
    for (const int b : kButtons) tap(b);
    tap(2), tap(2);  // it has no buttons under the sticks
    for (const Uint8 way : {SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT}) {
        SDL_SetJoystickVirtualHat(j, 0, way), loop(20ms);
        steps &= !learns.tick();
        SDL_SetJoystickVirtualHat(j, 0, SDL_HAT_CENTERED);
        steps &= let_go();
    }
    for (int axis = 0; axis < 2; axis++) {
        SDL_SetJoystickVirtualAxis(j, axis, axis ? -32767 : 32767), loop(20ms);
        steps &= !learns.tick();
        SDL_SetJoystickVirtualAxis(j, axis, 0);
        steps &= let_go();
    }
    tap(2), tap(2);  // nor a second stick
    check(steps && learns.step() == teach::kSteps, "each press is one step, also one that was used before");
    check(learns.table() == "a:b2,b:b1,x:b3,y:b0,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,back:b8,start:b9,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,leftx:a0,lefty:a1,", "the table is what was pressed");
    learns.keep();
    controls::taught(id);
    controls::hold(false);
    loop(50ms);
    check(SDL_IsGamepad(id) && controls::about(id).id == id && teach::is_taught(id), "from then on SDL knows it");
    SDL_Gamepad* pad = SDL_GetGamepadFromID(id);
    SDL_SetJoystickVirtualButton(j, 2, true);
    SDL_SetJoystickVirtualAxis(j, 1, -32767);
    loop(50ms);
    check(pad && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH) && SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) < -32000, "its buttons and its stick are where they belong");
    SDL_DetachVirtualJoystick(id);
    loop(100ms);
    controls::take_lost();
}

void steam(void (*check)(bool ok, const char* what), SDL_JoystickID id) {
    SDL_SetEventFilter([](void*, SDL_Event* e) { return !g_steam_open || steam_overlay::passes(*e); }, nullptr);
    SDL_Joystick* j = SDL_GetJoystickFromID(id);
    const auto button = [&](bool down) { SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_EAST, down), loop(60ms); };
    const auto stick = [&](bool right) { SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, right ? 32767 : 0), loop(60ms); };
    uint64_t time = 0;
    const auto held = [&] { return live::controls().read(time += 1000000).buttons != 0; };
    held();
    button(true);
    const bool before = held();
    g_steam_open = true;
    loop(60ms);
    held();
    check(before && !held(), "what is held when Steam's menu opens is let go in the game");
    button(false), button(true), stick(true);
    check(!held(), "the menu has the controller for itself");
    g_steam_open = false;
    button(false);
    const bool way = held();
    stick(false);
    held();
    check(way && !held(), "the game has it again afterwards, without a button from the menu");
    button(true);
    check(held(), "and hears the next one");
    button(false);
    SDL_SetEventFilter(nullptr, nullptr);
}

void map(void (*check)(bool ok, const char* what), SDL_JoystickID id) {
    SDL_Joystick* j = SDL_GetJoystickFromID(id);
    const auto button = [&](int b, bool down) { SDL_SetJoystickVirtualButton(j, b, down), loop(60ms); };
    const auto axis = [&](int a, int to) { SDL_SetJoystickVirtualAxis(j, a, (Sint16)to), loop(60ms); };
    const auto tap = [&](int b) { return g_ran = pad_map::kNone, button(b, true), button(b, false), g_ran; };
    check(tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) == pad_map::kMap, "L asks for the map");
    controls::on_map(true);
    button(SDL_GAMEPAD_BUTTON_EAST, true);
    const bool accepts = controls::hands().keys == hud::Hands::Accept;
    button(SDL_GAMEPAD_BUTTON_EAST, false), button(SDL_GAMEPAD_BUTTON_DPAD_LEFT, true);
    check(accepts && controls::hands().keys == hud::Hands::Left, "the map hears the buttons");
    button(SDL_GAMEPAD_BUTTON_DPAD_LEFT, false), axis(SDL_GAMEPAD_AXIS_LEFTX, 32767), axis(SDL_GAMEPAD_AXIS_RIGHTY, -32767);
    hud::Hands h = controls::hands();
    check(h.x == 1 && h.y == 0 && h.zoom == 1 && !h.keys, "the left stick moves, the right one brings it closer");
    axis(SDL_GAMEPAD_AXIS_LEFTX, 0), axis(SDL_GAMEPAD_AXIS_RIGHTY, 0), axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 32767);
    check(controls::hands().zoom == -1, "so does a trigger");
    axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
    check(tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) == pad_map::kMap && controls::marks().map == "B" && controls::marks().back == "A", "L closes it, and the signs name what is printed on the buttons in those places");
    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN, key.key.scancode = SDL_SCANCODE_ESCAPE, key.key.down = true;
    controls::options_wanted(), controls::event(key);
    const bool stays = !controls::options_wanted();
    controls::on_map(false), controls::event(key);
    check(stays && controls::options_wanted(), "Escape closes the map, without it the settings open");
    press(id, SDL_GAMEPAD_BUTTON_DPAD_UP);
}

void remote(void (*check)(bool ok, const char* what)) {
    const SDL_JoystickID id = plug(0x057E, 0x0306, "Nintendo Wii Remote", 0);
    loop(100ms);
    SDL_Joystick* j = SDL_GetJoystickFromID(id);
    const auto button = [&](int b, bool down, int ms = 20) { SDL_SetJoystickVirtualButton(j, b, down), loop(std::chrono::milliseconds(ms)); };
    constexpr int kA = SDL_GAMEPAD_BUTTON_EAST, kTwo = SDL_GAMEPAD_BUTTON_NORTH;
    button(SDL_GAMEPAD_BUTTON_WEST, true), button(SDL_GAMEPAD_BUTTON_WEST, false);
    button_names::Pad pad;
    controls::take_new(pad);
    uint64_t time = 0;
    const auto now = [&] { return live::controls().read(time += 1000000).buttons; };
    now(), g_ran = pad_map::kNone;
    button(kTwo, true, 150);
    const uint32_t jump = now();
    button(kA, true, 150);
    const uint32_t both = now();
    check(jump && both != jump && g_ran != pad_map::kMap, "a flip in the middle of a jump stays one");
    button(kA, false, 150), button(kTwo, false);
    now();
    for (const auto& [first, second] : {std::pair{kA, kTwo}, {kTwo, kA}}) {
        g_ran = pad_map::kNone;
        button(first, true), button(second, true, 150);
        now();
        const bool opens = g_ran == pad_map::kMap && !now();
        g_ran = pad_map::kNone;
        button(first, false, 100), button(second, false, 100);
        check(opens && g_ran == pad_map::kNone && !now(), "A and 2 together open the map, and the game does not hold either");
    }
    button(kA, true), button(kA, false, 10);
    bool heard = false;
    for (int i = 0; i < 15; i++) loop(10ms), heard |= now() != 0;
    check(heard && !now(), "a short A alone arrives");
    button(SDL_GAMEPAD_BUTTON_DPAD_UP, true);
    const uint32_t left = now();
    button(SDL_GAMEPAD_BUTTON_DPAD_UP, false);
    press(id, SDL_GAMEPAD_BUTTON_START);
    check(left == input::kLeft && controls::in_use(pad_map::kMap) == "A + 2" && controls::settings_in_use() == "+", "the directional pad lies as the Remote is held");
    SDL_DetachVirtualJoystick(id);
    loop(100ms);
}

}  // namespace

void controllers(void (*check)(bool ok, const char* what)) {
    if (!SDL_Init(SDL_INIT_GAMEPAD)) return check(false, SDL_GetError());
    controls::init();
    lesson(check);
    const SDL_JoystickID own = plug(0x045E, 0x0B12), fresh = plug(0x054C, 0x0CE6), pro = plug(0x057E, 0x2009);
    loop(100ms);
    button_names::Pad pad;
    g_options["buttons@" + key_of(own)] = pad_map::write(pad_map::by_place(true));
    press(own, SDL_GAMEPAD_BUTTON_NORTH);
    check(!controls::take_new(pad), "a controller whose buttons the player has chosen is not new");
    press(fresh, SDL_GAMEPAD_BUTTON_NORTH);
    press(pro, SDL_GAMEPAD_BUTTON_NORTH);
    const bool first = controls::take_new(pad) && pad.id == pro;
    press(fresh, SDL_GAMEPAD_BUTTON_NORTH);
    check(first && controls::take_new(pad) && pad.id == fresh, "two new ones are both asked about, whatever is printed on them");
    press(fresh, SDL_GAMEPAD_BUTTON_NORTH);
    press(pro, SDL_GAMEPAD_BUTTON_NORTH);
    check(!controls::take_new(pad), "once");

    pad_map::Map m = pad_map::by_place(true);
    m.assign(pad_map::kOptionsToo, SDL_GAMEPAD_BUTTON_RIGHT_STICK, pad_map::by_place(true));
    m.assign(pad_map::kFast, SDL_GAMEPAD_BUTTON_START, pad_map::by_place(true));
    controls::keep(controls::last(), m);
    check(controls::settings_in_use() == "R3", "the button that opens the settings is named, also the second one");

    controls::keep(controls::last(), pad_map::by_place(true));  // of the Pro Controller, which was used last
    const auto shown = [](int pictures) {
        g_options["button_pictures"] = std::to_string(pictures);
        controls::show_marks();
        return g_marks.two + g_marks.one + g_marks.flip;
    };
    check(shown(0) == "ABX" && shown(1).empty() && shown(4) == "ABX", "the game shows the buttons of the controller, its own, or a Nintendo one's");
    check(shown(2) == "BAY" && g_marks.brand == redraw::buttons::Brand::Xbox && shown(3) == "\u25CB\u2715\u25B3" && g_marks.brand == redraw::buttons::Brand::PlayStation, "or those in the same places of an Xbox or PlayStation one");
    shown(0);

    constexpr int kPulses = 20;
    std::thread game([] {
        for (int i = 0; i < kPulses; i++)
            for (const uint32_t on : {1u, 0u}) {
                g_news = on * live::kRumbles;
                g_news.notify_all();
                std::this_thread::sleep_for(on ? 17ms : 83ms);
            }
    });
    loop(kPulses * 100ms + 100ms);
    game.join();
    printf("      %d of %d pulses of one field\n", g_started.load(), kPulses);
    check(g_started >= kPulses * 3 / 4 && g_stopped >= g_started, "the shortest rumble is felt");

    const auto news = [](uint32_t now) {
        g_started = g_stopped = 0;
        g_news = now;
        g_news.notify_all();
        loop(100ms);
    };
    news(live::kRumbles);
    controls::hold(true);
    const bool still = g_started == 1 && g_stopped == 1;
    loop(100ms);
    controls::hold(false);
    loop(100ms);
    check(still && g_started == 2 && g_stopped == 1, "the motor stands still behind the options and goes on after them");
    steam(check, own);
    map(check, own);
    remote(check);
    SDL_DetachVirtualJoystick(pro);
    loop(100ms);
    controls::end();
    check(g_started >= 2 && g_stopped >= 2, "and stops at the end");
    SDL_Quit();
}
