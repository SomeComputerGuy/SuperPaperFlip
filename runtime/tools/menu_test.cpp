// What the options on computers decide without a window: the buttons, keys and sticks and the resolutions to offer.
#include <cmath>
#include <cstdio>
#include <ranges>
#include <set>
#include <string>
#include <vector>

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
    m.assign(kJump, SDL_GAMEPAD_BUTTON_SOUTH, usual);
    check(m.code[kJump] == SDL_GAMEPAD_BUTTON_SOUTH && m.code[kPixl] == SDL_GAMEPAD_BUTTON_EAST, "two functions swap their buttons");
    check(selects(m, SDL_GAMEPAD_BUTTON_SOUTH) && goes_back(m, SDL_GAMEPAD_BUTTON_EAST) && selects(usual, SDL_GAMEPAD_BUTTON_EAST) && goes_back(usual, SDL_GAMEPAD_BUTTON_SOUTH), "the menus select with the button that jumps");
    m.assign(kJump, SDL_GAMEPAD_BUTTON_EAST, usual);
    check(m == usual, "and back again");

    m = usual;
    m.assign(kSaveState, SDL_GAMEPAD_BUTTON_NORTH, usual);
    check(m.code[kSaveState] == SDL_GAMEPAD_BUTTON_NORTH && m.code[kFlip] == kNone && m.lent[kFlip] == SDL_GAMEPAD_BUTTON_NORTH && m.loses(kMute, SDL_GAMEPAD_BUTTON_SOUTH, usual) == kPixl, "a shortcut borrows a button");
    const Map borrowed = m;
    m.assign(kSaveState, SDL_GAMEPAD_BUTTON_NORTH, usual);
    check(m == usual, "and gives it back when it is chosen again");
    m = borrowed;
    m.assign(kSaveState, SDL_GAMEPAD_BUTTON_LEFT_STICK, usual);
    check(m.code[kFlip] == SDL_GAMEPAD_BUTTON_NORTH && m.function(SDL_GAMEPAD_BUTTON_LEFT_STICK) == kSaveState && m.loses(kLoadState, SDL_GAMEPAD_BUTTON_LEFT_STICK, usual) == kSaveState, "or takes another one");
    m = borrowed;
    m.assign(kMute, SDL_GAMEPAD_BUTTON_NORTH, usual);
    check(m.code[kMute] == SDL_GAMEPAD_BUTTON_NORTH && m.code[kSaveState] == kNone && m.lent[kFlip] == SDL_GAMEPAD_BUTTON_NORTH, "a second shortcut takes the first one's place");
    check(usual.loses(kFlip, SDL_GAMEPAD_BUTTON_SOUTH, usual) == kNone && usual.loses(kMute, SDL_GAMEPAD_BUTTON_START, usual) == kOptions, "who would be left without a button is known before");

    bool good = true;
    for (const bool keys : {false, true}) {
        const Map start = keys ? usual_keys() : usual;
        uint32_t x = 12345;
        const auto random = [&](int n) { return (int)((x = x * 1664525 + 1013904223) >> 16) % n; };
        for (int run = 0; run < 200; run++) {
            Map all = start;
            for (int i = 0; i < 40; i++) {
                all.assign(random(kFunctions), start.code[kOrder[random(kFunctions)]] == kNone ? (keys ? kWheelUp : kLeftTrigger) : start.code[kOrder[random(4)]], start);
                std::multiset<int> used;
                for (int f = 0; f < kFunctions; f++) {
                    if (all.code[f] != kNone) used.insert(all.code[f]);
                    if (start.code[f] != kNone && all.code[f] == kNone) good &= all.lent[f] != kNone && start.code[all.function(all.lent[f])] == kNone;
                }
                for (const int code : used) good &= used.count(code) == 1;
                good &= read(write(all), keys) == all;
            }
            for (int f = 0; f < kFunctions; f++)
                if (start.code[f] == kNone && all.code[f] != kNone) all.assign(f, all.code[f], start);
            for (int f = 0; f < kFunctions; f++) good &= (all.code[f] == kNone) == (start.code[f] == kNone) && all.lent[f] == kNone;
        }
    }
    check(good, "no order of changes takes a button away for good, or gives it to two");

    check(by_letters(true, {SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_WEST}) == usual, "the letters of Nintendo's controllers are the usual places");
    const Map letters = by_letters(true, {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH});
    check(letters.code[kJump] == SDL_GAMEPAD_BUTTON_SOUTH && letters.code[kQuick] == SDL_GAMEPAD_BUTTON_NORTH && by_letters(true, {0, 1, kNone, kNone}) == usual, "by letters, if there are all four");
    check(with_shortcuts(letters, borrowed, usual).code[kSaveState] == SDL_GAMEPAD_BUTTON_NORTH, "the shortcuts stay");

    const Map keys = usual_keys();
    check(more_keys(keys, kLeft) == std::vector<int>{SDL_SCANCODE_A} && more_keys(keys, kPlus).size() == 2, "W A S D and others do it too");
    m = keys;
    m.assign(kMute, SDL_SCANCODE_A, keys);
    check(more_keys(m, kLeft).empty() && m.function(SDL_SCANCODE_A) == kMute, "until they are given to something else");
    check(key_assignable(kWheelUp) && key_assignable(kMouse + SDL_BUTTON_RIGHT) && !key_assignable(kMouse + SDL_BUTTON_LEFT) && !key_assignable(SDL_SCANCODE_ESCAPE) && !key_assignable(SDL_SCANCODE_F11), "the left mouse button and Escape stay what they are");

    check(read(write(m), true) == m && read(write(usual)) == usual && !read(write(m)), "what is written is read again");
    std::string old = write(usual);
    for (int commas = 0; size_t i : std::views::iota(size_t(0), old.size()))
        if (old[i] == ',' && ++commas == 15) {
            old.resize(i);
            break;
        }
    check(read(old) == usual, "and so is one from before the shortcuts");
    check(!read("") && !read("1,2,3") && !read(write(usual) + ",4") && !read("99" + write(usual).substr(1)) && !read("x" + write(usual)), "a damaged setting is not used");

    const Sticks worn{{30, 80}, {5, 100}};
    check(read_sticks(write(worn)) == worn && read_sticks("") == Sticks{} && read_sticks("60,100,15,100") == Sticks{} && read_sticks("15,100,15") == Sticks{}, "the sticks are written and read");
    const Push small = scaled({0.2f, 0.2f}, worn.left), half = scaled({0.55f, 0}, worn.left), all = scaled({0, -0.9f}, worn.left);
    check(small.x == 0 && small.y == 0 && std::fabs(half.x - 0.5f) < 0.001f && all.y == -1, "nothing in the dead zone, everything at the full push");

    using List = std::vector<int>;
    check(resolutions(1080, 0) == List{0, 480, 720, 1080, 1440}, "a 1080p display is offered one more");
    check(resolutions(2160, 0) == List{0, 480, 720, 1080, 1440, 2160}, "a 4K display is offered all");
    check(resolutions(768, 2160) == List{0, 480, 720, 1080, 1440, 2160}, "the saved one stays");
    check(resolutions(480, 720, 1440) == List{0, 480, 720, 1440}, "the device's usual one stays");
    check(resolutions(480, 0) == List{0, 480, 720}, "a small display is offered few");
    printf(g_failed ? "%d failed\n" : "all passed\n", g_failed);
    return g_failed != 0;
}
