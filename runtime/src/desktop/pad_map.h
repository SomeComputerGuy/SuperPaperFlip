// Which button of a controller does what in the game; the player can change it (Android's InputMapper).
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace desktop::pad_map {

enum Function { kJump, kPixl, kFlipToo, kQuick, kFlip, kShake, kShakeToo, kPointer, kOptions, kPlus, kOptionsToo, kUp, kDown, kLeft, kRight, kFunctions };
// as the options list them
constexpr Function kOrder[kFunctions] = {kJump, kPixl, kFlip, kFlipToo, kQuick, kPointer, kShake, kShakeToo, kPlus, kOptions, kOptionsToo, kUp, kDown, kLeft, kRight};
// buttons beside those of SDL_GamepadButton
constexpr int kNone = -1, kLeftTrigger = 100, kRightTrigger = 101;

struct Map {
    std::array<int, kFunctions> code;
    // It goes to this button; the function that had it gets the button of this one, or a free one when this one had none.
    void assign(int function, int to);
    int function(int button) const;  // kNone: it does nothing
    bool operator==(const Map&) const = default;
};
Map usual(bool right_stick);  // the right stick points: no button does
uint32_t bits(int function);  // of input::PadButton that do it (input/layout.h)

std::string write(const Map& map);
std::optional<Map> read(const std::string& written);

// in the menus the button that jumps selects, the right or the lower one, and the other one goes back
bool selects(const Map& map, int button);
bool goes_back(const Map& map, int button);

}  // namespace desktop::pad_map
