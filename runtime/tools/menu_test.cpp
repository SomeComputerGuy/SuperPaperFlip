// What the options on computers decide without a window: the buttons of a controller and the resolutions to offer.
#include <cstdio>
#include <set>

#include "desktop/pad_map.h"
#include "desktop/resolutions.h"
#include "input/controls.h"

using namespace desktop;

static int g_failed = 0;

static void check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    g_failed += !ok;
}

int main() {
    using namespace pad_map;
    const Map usual = pad_map::usual(true), one_stick = pad_map::usual(false);
    check(usual.function(SDL_GAMEPAD_BUTTON_START) == kOptions && bits(kOptions) == 0, "Start is the app's, the game does not hear it");
    check(bits(usual.function(SDL_GAMEPAD_BUTTON_BACK)) == input::kSelect, "Select is the game's menu");
    check(usual.function(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) == kNone && one_stick.function(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) == kPointer, "the pointer has a button only without a right stick");

    check(usual.function(SDL_GAMEPAD_BUTTON_LEFT_STICK) == kNone, "the left stick, pressed, does nothing");

    Map m = usual;
    m.assign(kJump, SDL_GAMEPAD_BUTTON_SOUTH);
    check(m.code[kJump] == SDL_GAMEPAD_BUTTON_SOUTH && m.code[kPixl] == SDL_GAMEPAD_BUTTON_EAST, "two functions swap their buttons");
    check(selects(m, SDL_GAMEPAD_BUTTON_SOUTH) && goes_back(m, SDL_GAMEPAD_BUTTON_EAST) && selects(usual, SDL_GAMEPAD_BUTTON_EAST) && goes_back(usual, SDL_GAMEPAD_BUTTON_SOUTH), "the menus select with the button that jumps");
    m.assign(kJump, SDL_GAMEPAD_BUTTON_EAST);
    check(m == usual, "and back again");

    m = usual;
    m.assign(kPointer, SDL_GAMEPAD_BUTTON_NORTH);
    check(m.code[kPointer] == SDL_GAMEPAD_BUTTON_NORTH && m.code[kFlip] == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "a function without a button leaves the free one");
    m = one_stick;
    m.assign(kOptionsToo, SDL_GAMEPAD_BUTTON_NORTH);
    check(m.code[kOptionsToo] == SDL_GAMEPAD_BUTTON_NORTH && m.code[kFlip] == SDL_GAMEPAD_BUTTON_LEFT_STICK, "with every button in use a stick, pressed, is the free one");
    m = usual;
    m.assign(kPointer, SDL_GAMEPAD_BUTTON_NORTH);
    for (int f = 0; f < kFunctions; f++)
        for (const int button : usual.code) {
            if (button == kNone) continue;
            Map all = usual;
            all.assign(f, button);
            std::set<int> used;
            for (const int c : all.code)
                if (c != kNone) used.insert(c);
            int without = 0;
            for (const int c : all.code) without += c == kNone;
            if (all.code[f] != button || (int)used.size() + without != kFunctions || without > 2) check(false, "every function keeps a button of its own");
        }

    check(read(write(m)) == m && read(write(usual)) == usual, "what is written is read again");
    check(!read("") && !read("1,2,3") && !read(write(usual) + ",4") && !read("99" + write(usual).substr(1)) && !read("x" + write(usual)), "a damaged setting is not used");

    using List = std::vector<int>;
    check(resolutions(1080, 0) == List{0, 480, 720, 1080, 1440}, "a 1080p display is offered one more");
    check(resolutions(2160, 0) == List{0, 480, 720, 1080, 1440, 2160}, "a 4K display is offered all");
    check(resolutions(768, 2160) == List{0, 480, 720, 1080, 1440, 2160}, "the saved one stays");
    check(resolutions(480, 720, 1440) == List{0, 480, 720, 1440}, "the device's usual one stays");
    check(resolutions(480, 0) == List{0, 480, 720}, "a small display is offered few");
    printf(g_failed ? "%d failed\n" : "all passed\n", g_failed);
    return g_failed != 0;
}
