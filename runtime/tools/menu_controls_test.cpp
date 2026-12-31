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

namespace desktop::options {
int number(const std::string& name, int otherwise) { return g_options.contains(name) ? std::stoi(g_options[name]) : otherwise; }
std::string word(const std::string& name, const std::string& otherwise) { return g_options.contains(name) ? g_options[name] : otherwise; }
bool set(const std::string& name, const std::string& value) {
    g_options[name] = value;
    return true;
}
bool set(const std::string& name, int value) { return set(name, std::to_string(value)); }
}  // namespace desktop::options

namespace desktop::shortcuts { void run(int) {} }
static redraw::buttons::Marks g_marks;
namespace redraw::buttons { void use(const Marks& m) { g_marks = m; } }

namespace ui {
std::string text(const std::string& name, const std::vector<std::string>&) { return name; }
std::vector<std::string> text_list(const std::string&) { return {}; }
}  // namespace ui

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

SDL_JoystickID plug(Uint16 vendor, Uint16 product) {
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.vendor_id = vendor, d.product_id = product;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT, d.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
    d.name = "Test";
    d.Rumble = rumble;
    return SDL_AttachVirtualJoystick(&d);
}

void loop(std::chrono::milliseconds time) {
    for (const auto until = std::chrono::steady_clock::now() + time; std::chrono::steady_clock::now() < until;) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 50))
            do controls::event(e);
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

}  // namespace

void controllers(void (*check)(bool ok, const char* what)) {
    if (!SDL_Init(SDL_INIT_GAMEPAD)) return check(false, SDL_GetError());
    controls::init();
    const SDL_JoystickID own = plug(0x045E, 0x0B12), fresh = plug(0x054C, 0x0CE6), pro = plug(0x057E, 0x2009);
    loop(100ms);
    button_names::Pad pad;
    g_options["buttons@" + key_of(own)] = pad_map::write(pad_map::usual(true));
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

    pad_map::Map m = pad_map::usual(true);
    m.assign(pad_map::kOptionsToo, SDL_GAMEPAD_BUTTON_RIGHT_STICK, pad_map::usual(true));
    m.assign(pad_map::kFast, SDL_GAMEPAD_BUTTON_START, pad_map::usual(true));
    controls::keep(controls::last(), m);
    check(controls::settings_in_use() == "R3", "the button that opens the settings is named, also the second one");

    controls::keep(controls::last(), pad_map::usual(true));  // of the Pro Controller, which was used last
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
    SDL_DetachVirtualJoystick(pro);
    loop(100ms);
    controls::end();
    check(g_started >= 2 && g_stopped >= 2, "and stops at the end");
    SDL_Quit();
}
