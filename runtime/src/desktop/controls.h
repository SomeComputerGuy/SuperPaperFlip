// Controllers, keyboard and mouse, handed to the game's Remote (input/controls.h; what each does: pad_map.h, input/layout.h).
#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "pad_map.h"

namespace desktop::controls {

void init();
void event(const SDL_Event& e);
bool connected();       // a controller
bool options_wanted();  // since the last call: the button or key for the options was pressed

// While the options are open the game hears nothing, and what is still held when they close was not pressed in the game.
void hold(bool on);
struct Press {
    SDL_JoystickID pad;
    int button;  // as in pad_map::Map
    bool down;
};
bool next(Press& press);  // of the controllers while hold() is on

// The controller whose buttons the options show: the one used last. Without one: those of every controller that has none of its own.
std::string name();  // empty: there is none
pad_map::Map map();
pad_map::Map map_of(SDL_JoystickID pad);
pad_map::Map usual();
void keep(const pad_map::Map& map);
std::vector<std::string> function_names();
std::string mark(int function);  // what is printed on its button

}  // namespace desktop::controls
