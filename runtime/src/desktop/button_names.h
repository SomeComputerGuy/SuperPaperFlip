// What is printed on the buttons of a controller, and what the keys are called.
#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "pad_map.h"

namespace desktop::button_names {

struct Pad {
    SDL_JoystickID id = 0;
    std::string key, name;       // key: of its settings; empty: there is no controller
    SDL_GamepadType type = SDL_GAMEPAD_TYPE_UNKNOWN;
    SDL_GamepadButtonLabel face[4] = {};  // south, east, west, north
    uint32_t has = ~0u;          // its buttons, then the two triggers
    bool one_stick = false;
    bool known = false;          // what is printed on its buttons
    bool wii_remote = false;     // with its own buttons, not those of a Classic Controller
    bool sideways = false;
};
Pad describe(SDL_Gamepad* pad);
bool is_sony(const Pad& pad);
enum class Style { Xbox, PlayStation, Nintendo };
Pad like(Style style);  // the usual one of that kind

constexpr const char* kMapOnRemote = "A + 2";

pad_map::Map usual(const Pad& pad);     // the four on the right by what is printed on them; PlayStation's signs and unknown ones: A at the bottom
pad_map::Map by_place(const Pad& pad);  // as on Nintendo's controllers

std::string short_mark(const Pad& pad, int button);  // as it is printed; empty: it has no such button, or no name
std::string mark(const Pad& pad, int button);        // as it stands in a sentence
std::string place(const Pad& pad, int button);       // the same, with its place for the four on the right
std::string key(int code);                           // of the keyboard or the mouse, as the player's layout names it

std::vector<std::string> functions();  // what each function is called

}  // namespace desktop::button_names
