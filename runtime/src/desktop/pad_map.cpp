#include "pad_map.h"

#include <algorithm>
#include <charconv>

#include "../input/controls.h"

namespace desktop::pad_map {
namespace {

constexpr Map kUsual = {{SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
                         kLeftTrigger, kRightTrigger, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK, kNone,
                         SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT}};
constexpr uint32_t kBits[kFunctions] = {input::kEast, input::kSouth, input::kShoulderRight, input::kWest, input::kNorth, input::kTriggerLeft, input::kTriggerRight, input::kShoulderLeft,
                                        0, input::kSelect, 0, input::kPadUp, input::kPadDown, input::kPadLeft, input::kPadRight};

int menu_button(const Map& map) { return map.code[kJump] == SDL_GAMEPAD_BUTTON_SOUTH ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST; }

}  // namespace

Map usual(bool right_stick) {
    Map m = kUsual;
    if (right_stick) m.code[kPointer] = kNone;
    return m;
}

int Map::function(int button) const {
    const auto at = button == kNone ? code.end() : std::ranges::find(code, button);
    return at == code.end() ? kNone : (int)(at - code.begin());
}

void Map::assign(int i, int to) {
    int before = code[i];
    const auto free = [&](int button) { return button != kNone && function(button) == kNone; };
    if (before == kNone && free(kUsual.code[i])) before = kUsual.code[i];
    if (before == kNone)
        if (const auto at = std::ranges::find_if(kUsual.code, free); at != kUsual.code.end()) before = *at;
    for (const int stick : {SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK})
        if (before == kNone && free(stick)) before = stick;
    if (const int other = function(to); other != kNone && other != i) code[other] = before;
    code[i] = to;
}

uint32_t bits(int function) { return function == kNone ? 0 : kBits[function]; }

std::string write(const Map& map) {
    std::string s;
    for (const int c : map.code) s += (s.empty() ? "" : ",") + std::to_string(c);
    return s;
}

std::optional<Map> read(const std::string& s) {
    Map m;
    const char *at = s.data(), *end = at + s.size();
    for (int i = 0; i < kFunctions; i++) {
        if (i && (at == end || *at++ != ',')) return std::nullopt;
        const auto [next, error] = std::from_chars(at, end, m.code[i]);
        const int c = m.code[i];
        if (error != std::errc() || (c != kNone && c != kLeftTrigger && c != kRightTrigger && (c < 0 || c >= SDL_GAMEPAD_BUTTON_COUNT || c == SDL_GAMEPAD_BUTTON_GUIDE))) return std::nullopt;
        at = next;
    }
    return at == end ? std::optional(m) : std::nullopt;
}

bool selects(const Map& map, int button) { return button == menu_button(map); }
bool goes_back(const Map& map, int button) { return button == (menu_button(map) == SDL_GAMEPAD_BUTTON_SOUTH ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH); }

}  // namespace desktop::pad_map
