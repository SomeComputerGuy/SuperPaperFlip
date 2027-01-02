// What the options on computers decide without a window: the buttons, keys and sticks, a hint, and where the window opens again.
#include <cmath>
#include <cstdio>
#include <ranges>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "desktop/button_names.h"
#include "desktop/once_hint.h"
#include "desktop/pad_map.h"
#include "input/controls.h"

using namespace desktop;

static int g_failed = 0;

static void check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    g_failed += !ok;
}

void controllers(void (*check)(bool ok, const char* what));  // menu_controls_test.cpp
void window_places(void (*check)(bool ok, const char* what));  // frame_test.cpp
void browsing(void (*check)(bool ok, const char* what));  // browse_test.cpp
void errands(void (*check)(bool ok, const char* what));  // errands_test.cpp
void texts(void (*check)(bool ok, const char* what));  // texts_test.cpp

int main() {
    using namespace pad_map;
    const Map usual = pad_map::by_place(true), one_stick = pad_map::by_place(false);
    check(usual.function(SDL_GAMEPAD_BUTTON_START) == kOptions && bits(kOptions) == 0, "Start is the app's, the game does not hear it");
    check(bits(usual.function(SDL_GAMEPAD_BUTTON_BACK)) == input::kSelect, "Select is the game's menu");
    check(usual.code[kPointer] == kNone && one_stick.function(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) == kPointer, "the pointer has a button only without a right stick");
    check(usual.function(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) == kMap && one_stick.function(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) == kMap && one_stick.code[kFlipToo] == kNone && one_stick.code[kFlip] != kNone && of_the_app(kMap) && !bits(kMap), "the map has L, or R where L points");
    button_names::Pad wii;
    wii.key = "x", wii.one_stick = wii.wii_remote = wii.sideways = true;
    wii.face[0] = SDL_GAMEPAD_BUTTON_LABEL_B, wii.face[1] = SDL_GAMEPAD_BUTTON_LABEL_A;
    const Map remote = button_names::usual(wii);
    check(remote.function(SDL_GAMEPAD_BUTTON_START) == kOptions && remote.function(SDL_GAMEPAD_BUTTON_BACK) == kPlus && remote.code[kMap] == kNone && button_names::short_mark(wii, SDL_GAMEPAD_BUTTON_START) == "+" && button_names::by_place(wii) == remote, "+ and - of a Wii Remote do what they do on the others, no single button opens the map");
    check(button_names::short_mark(wii, remote.code[kJump]) == "2" && button_names::short_mark(wii, remote.code[kPixl]) == "1" && button_names::short_mark(wii, remote.code[kFlip]) == "A", "the rest is as on a Wii");
    const auto four = [](const MapButtons& b, int select, int back, int mario, int guide) { return b.select == select && b.back == back && b.mario == mario && b.guide == guide; };
    check(four(map_buttons(usual, usual), SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH), "A, B, Y and X on the map");

    check(usual.function(SDL_GAMEPAD_BUTTON_LEFT_STICK) == kNone, "the left stick, pressed, does nothing");

    Map m = usual;
    m.assign(kJump, SDL_GAMEPAD_BUTTON_SOUTH, usual);
    check(m.code[kJump] == SDL_GAMEPAD_BUTTON_SOUTH && m.code[kPixl] == SDL_GAMEPAD_BUTTON_EAST, "two functions swap their buttons");
    const auto in_menus = [](const Map& map, const Map& usual, int select, int back) {
        const MenuButtons b = menu_buttons(map, usual);
        return b.select == select && b.back == back;
    };
    check(in_menus(m, usual, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST) && in_menus(usual, usual, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH), "the menus select with the button that jumps");
    m.assign(kJump, SDL_GAMEPAD_BUTTON_EAST, usual);
    check(m == usual, "and back again");

    const Map xbox = by_letters(true, {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH});
    const Map game_cube = by_letters(true, {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_NORTH});
    bool a_and_b = true;
    for (const int jump : {(int)SDL_GAMEPAD_BUTTON_WEST, (int)SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, kLeftTrigger}) {
        m = xbox;
        m.assign(kJump, jump, xbox);
        a_and_b &= in_menus(m, xbox, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST);
    }
    check(a_and_b, "A selects and B goes back while another button jumps");
    check(in_menus(game_cube, game_cube, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST), "on a GameCube controller its own B goes back");
    m = xbox;
    m.assign(kPixl, SDL_GAMEPAD_BUTTON_NORTH, xbox);
    check(in_menus(m, xbox, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_NORTH), "the button for the Pixl goes back where the player put it");
    m.assign(kPixl, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, xbox);
    check(in_menus(m, xbox, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST), "but not one of the shoulder buttons, which change the page");
    m = xbox;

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

    // the ways to a controller that cannot open the settings any more
    using Changes = std::vector<std::pair<int, int>>;
    for (const auto& [changes, last, to] : {std::tuple{Changes{{kOptionsToo, SDL_GAMEPAD_BUTTON_RIGHT_STICK}, {kFast, SDL_GAMEPAD_BUTTON_START}}, kSaveState, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
                                            {{{kOptionsToo, SDL_GAMEPAD_BUTTON_START}}, kFast, SDL_GAMEPAD_BUTTON_START},
                                            {{{kOptionsToo, SDL_GAMEPAD_BUTTON_RIGHT_STICK}, {kFast, SDL_GAMEPAD_BUTTON_START}}, kOptionsToo, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
                                            {{{kSaveState, SDL_GAMEPAD_BUTTON_NORTH}}, kFlip, SDL_GAMEPAD_BUTTON_START}}) {
        m = usual;
        bool free = true;
        for (const auto& [f, button] : changes) free &= !m.shuts_settings(f, button, usual), m.assign(f, button, usual);
        check(free && m.opens_settings() && m.shuts_settings(last, to, usual), "the last button for the settings stays");
    }

    bool good = true;
    int refused = 0;
    for (const bool keys : {false, true}) {
        const Map start = keys ? usual_keys() : usual;
        uint32_t x = 12345;
        const auto random = [&](int n) { return (int)((x = x * 1664525 + 1013904223) >> 16) % n; };
        for (int run = 0; run < 200; run++) {
            Map all = start;
            for (int i = 0; i < 40; i++) {
                const int f = random(kFunctions);
                const int to = start.code[kOrder[random(kFunctions)]] == kNone ? (keys ? kWheelUp : kLeftTrigger) : !keys && random(3) == 0 ? (random(2) ? SDL_GAMEPAD_BUTTON_START : SDL_GAMEPAD_BUTTON_RIGHT_STICK) : start.code[kOrder[random(4)]];
                if (all.shuts_settings(f, to, start)) {
                    good &= all.function(to) == kOptions || all.function(to) == kOptionsToo;
                    refused++;
                    continue;
                }
                all.assign(f, to, start);
                good &= keys || all.opens_settings();
                std::multiset<int> used;
                for (int f = 0; f < kFunctions; f++) {
                    if (all.code[f] != kNone) used.insert(all.code[f]);
                    if (start.code[f] != kNone && all.code[f] == kNone) good &= all.lent[f] != kNone && start.code[all.function(all.lent[f])] == kNone;
                }
                for (const int code : used) good &= used.count(code) == 1;
                good &= read(write(all), start, keys) == all;
            }
            for (int f = 0; f < kFunctions; f++)
                if (start.code[f] == kNone && all.code[f] != kNone) all.assign(f, all.code[f], start);
            for (int f = 0; f < kFunctions; f++) good &= (all.code[f] == kNone) == (start.code[f] == kNone) && all.lent[f] == kNone;
        }
    }
    check(good && refused, "no order of changes takes a button away for good, gives it to two or leaves none for the settings");

    check(by_letters(true, {SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_WEST}) == usual, "the letters of Nintendo's controllers are the usual places");
    const Map letters = by_letters(true, {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH});
    check(letters.code[kJump] == SDL_GAMEPAD_BUTTON_SOUTH && letters.code[kQuick] == SDL_GAMEPAD_BUTTON_NORTH && by_letters(true, {0, 1, kNone, kNone}) == usual, "by letters, if there are all four");
    m = with_faces(borrowed, letters, usual);
    check(m.code[kSaveState] == SDL_GAMEPAD_BUTTON_NORTH && m.code[kJump] == SDL_GAMEPAD_BUTTON_SOUTH && with_faces(m, usual, usual) == borrowed, "the shortcuts stay in the guide");
    m = usual;
    m.assign(kShake, SDL_GAMEPAD_BUTTON_RIGHT_STICK, usual);
    m.assign(kPlus, SDL_GAMEPAD_BUTTON_START, usual);
    m.assign(kOptionsToo, SDL_GAMEPAD_BUTTON_LEFT_STICK, usual);
    m.assign(kFast, SDL_GAMEPAD_BUTTON_BACK, usual);
    Map guided = m;
    for (const int f : {kJump, kPixl, kFlip, kQuick}) guided.code[f] = letters.code[f];
    check(with_faces(m, letters, usual) == guided && with_faces(guided, usual, usual) == m, "and so do the player's other changes");
    m = usual;
    m.assign(kJump, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, usual);
    m.assign(kPixl, SDL_GAMEPAD_BUTTON_START, usual);
    check(with_faces(m, usual, usual) == usual, "what had one of the four gets another one");

    OnceHint hint(8000);
    check(!hint.look(false, 0) && !hint.look(false, 9000) && !hint.seen(), "a hint waits while something covers it");
    check(hint.look(true, 9000) && hint.look(true, 12000) && !hint.look(false, 13000) && hint.look(true, 60000) && hint.look(true, 67999) && !hint.seen(), "and comes again if it was covered too early");
    check(!hint.look(true, 68000) && hint.seen() && !hint.look(true, 99000), "once it was seen it stays away");

    const Map keys = usual_keys();
    check(more_keys(keys, kLeft) == std::vector<int>{SDL_SCANCODE_A} && more_keys(keys, kPlus).size() == 2, "W A S D and others do it too");
    m = keys;
    m.assign(kMute, SDL_SCANCODE_A, keys);
    check(more_keys(m, kLeft).empty() && m.function(SDL_SCANCODE_A) == kMute, "until they are given to something else");
    check(key_assignable(kWheelUp) && key_assignable(kMouse + SDL_BUTTON_RIGHT) && !key_assignable(kMouse + SDL_BUTTON_LEFT) && !key_assignable(SDL_SCANCODE_ESCAPE) && !key_assignable(SDL_SCANCODE_F11), "the left mouse button and Escape stay what they are");

    check(read(write(m), keys, true) == m && read(write(usual), usual) == usual && !read(write(m), usual), "what is written is read again");
    std::string old = write(usual);
    for (int commas = 0; size_t i : std::views::iota(size_t(0), old.size()))
        if (old[i] == ',' && ++commas == 15) {
            old.resize(i);
            break;
        }
    check(read(old, usual) == usual, "and so is one from before the shortcuts");
    m = usual;
    m.assign(kQuick, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, usual);
    old = write(m), old.resize(old.rfind(','));
    check(read(old, usual)->function(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) == kQuick && read(old, usual)->code[kMap] == kNone, "the map takes no button that the player has given to something else");
    check(!read("", usual) && !read("1,2,3", usual) && !read(write(usual) + ",4", usual) && !read("99" + write(usual).substr(1), usual) && !read("x" + write(usual), usual), "a damaged setting is not used");

    const Sticks worn{{30, 80}, {5, 100}};
    check(read_sticks(write(worn)) == worn && read_sticks("") == Sticks{} && read_sticks("60,100,15,100") == Sticks{} && read_sticks("15,100,15") == Sticks{}, "the sticks are written and read");
    const Push small = scaled({0.2f, 0.2f}, worn.left), half = scaled({0.55f, 0}, worn.left), all = scaled({0, -0.9f}, worn.left);
    check(small.x == 0 && small.y == 0 && std::fabs(half.x - 0.5f) < 0.001f && all.y == -1, "nothing in the dead zone, everything at the full push");
    controllers(check);
    window_places(check);
    browsing(check);
    errands(check);
    texts(check);
    printf(g_failed ? "%d failed\n" : "all passed\n", g_failed);
    return g_failed != 0;
}
