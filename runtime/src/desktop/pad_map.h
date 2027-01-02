// Which button of a controller and which key does what in the game; the player can change it (Android's InputMapper).
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace desktop::pad_map {

enum Function {
    kJump, kPixl, kFlipToo, kQuick, kFlip, kShake, kShakeToo, kPointer, kOptions, kPlus, kOptionsToo, kUp, kDown, kLeft, kRight,
    kPointUp, kPointDown, kPointLeft, kPointRight, kSaveState, kLoadState, kMute, kFullscreen, kFast, kNextCharacter, kNextPixl, kMap, kFunctions
};
// as the options list them
constexpr Function kOrder[kFunctions] = {kJump, kPixl, kFlip, kFlipToo, kQuick, kPointer, kShake, kShakeToo, kPlus, kMap, kOptions, kOptionsToo, kUp, kDown, kLeft, kRight,
                                         kPointUp, kPointDown, kPointLeft, kPointRight, kFast, kNextCharacter, kNextPixl, kSaveState, kLoadState, kMute, kFullscreen};
// buttons beside those of SDL_GamepadButton
constexpr int kNone = -1, kLeftTrigger = 100, kRightTrigger = 101;
// keys beside those of SDL_Scancode: kMouse + SDL's number of the button
constexpr int kMouse = 1000, kWheelUp = 1100, kWheelDown = 1101;

constexpr std::array<int, kFunctions> nothing() {
    std::array<int, kFunctions> a{};
    a.fill(kNone);
    return a;
}

// A function without a usual button borrows one from another and gives it back; the others swap theirs, so that each of them has
// a button or waits for the one that it lent.
struct Map {
    std::array<int, kFunctions> code = nothing();
    std::array<int, kFunctions> lent = nothing();  // what the function gets back when its borrower lets go
    void assign(int function, int to, const Map& usual);
    int loses(int function, int to, const Map& usual) const;  // the function that assign() would leave without a button, or kNone
    int function(int code) const;                             // kNone: it does nothing
    bool opens_settings() const { return code[kOptions] != kNone || code[kOptionsToo] != kNone; }
    // After assign() none would open the settings any more, but one does now: function(to). That is not done.
    bool shuts_settings(int function, int to, const Map& usual) const;
    bool operator==(const Map&) const = default;

private:
    void give_back(int function);
};
Map by_place(bool right_stick);  // the right stick points: no button does
// The four on the right by what is printed on them: `letter[i]` is the button with the A, B, X and Y.
Map by_letters(bool right_stick, const std::array<int, 4>& letter);
// The four on the right as they are in `faces`. The player's other changes and shortcuts stay; what had one of the four gets the one
// that was there before.
Map with_faces(const Map& map, const Map& faces, const Map& usual);
uint32_t bits(int function);  // of input::PadButton that do it (input/layout.h)
bool of_the_app(int function);  // it is none of the game's

Map usual_keys();
bool key_assignable(int code);
std::vector<int> more_keys(const Map& keys, int function);  // which do it too until they are given to something else

std::string write(const Map& map);
std::optional<Map> read(const std::string& written, const Map& usual, bool keys = false);

// In the menus the button that jumps selects, if it is the A or the B of the usual map, else its A does. The one for the Pixl goes back,
// if it is one of the four on the right and does not select, else the other one of A and B.
struct MenuButtons {
    int select, back;
};
MenuButtons menu_buttons(const Map& map, const Map& usual);
struct MapButtons {
    int select, back, mario, guide;
};
MapButtons map_buttons(const Map& map, const Map& usual);

constexpr int kStickStep = 5, kDeadMost = 45, kFullLeast = 50;
struct Zone {
    int dead = 15, full = 100;  // percent of the way
    bool operator==(const Zone&) const = default;
};
struct Sticks {
    Zone left, right;
    bool operator==(const Sticks&) const = default;
};
struct Push {
    float x = 0, y = 0;
};
Push scaled(Push push, const Zone& zone);  // what the game gets
std::string write(const Sticks& sticks);
Sticks read_sticks(const std::string& written);

}  // namespace desktop::pad_map
