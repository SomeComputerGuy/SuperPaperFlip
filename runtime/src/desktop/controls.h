// Controllers, keyboard and mouse, handed to the game's Remote (input/controls.h; what each does: pad_map.h, input/layout.h).
#pragma once
#include <SDL3/SDL.h>

#include <string>

#include "button_names.h"
#include "pad_map.h"

namespace desktop::controls {

void init();
void end();  // before SDL's
void event(const SDL_Event& e);
void tick();
bool options_wanted();  // since the last call: the button or key for the options was pressed

// While the options are open the game hears nothing, and what is still held when they close was not pressed in the game.
void hold(bool on);
struct Press {
    SDL_JoystickID pad;
    int button;  // as in pad_map::Map
    bool down;
};
bool next(Press& press);  // of the controllers while hold() is on

// The controller whose settings the options show: the one used last. Without one: those of every controller that has none of its own.
button_names::Pad last();
pad_map::Map map(const button_names::Pad& pad);
pad_map::Map map_of(SDL_JoystickID pad);
struct Choosing {
    int choose, back;
};
Choosing in_menu(const button_names::Pad& pad);    // as the player has set the controller, like everywhere in the options
Choosing at_start(const button_names::Pad& pad);   // on the pages before the game: the lower button chooses until it is set
std::string choosing_hint(const button_names::Pad& pad, const Choosing& buttons);  // empty without a controller
void keep(const button_names::Pad& pad, const pad_map::Map& map);
pad_map::Sticks sticks(const button_names::Pad& pad);
void keep(const button_names::Pad& pad, const pad_map::Sticks& sticks);
pad_map::Push stick(SDL_JoystickID pad, bool right);  // as it is pushed, +y = down

pad_map::Map keys();
void keep_keys(const pad_map::Map& map);
int function_of_key(int code);  // with those that do it too
int wheel_code(const SDL_MouseWheelEvent& wheel);

int rumble_strength();  // 0 to 2
bool can_rumble();      // the controller used last
void test_rumble();

// Once each: a controller without settings of its own, at its first button, and the loss of the only one, which was in use.
bool take_new(button_names::Pad& pad);
SDL_JoystickID take_unknown();   // one that SDL does not know (teach.h), at its first button
void taught(SDL_JoystickID id);  // it knows it now
button_names::Pad about(SDL_JoystickID id);
bool take_lost();
bool connected();
void show_marks();  // the player chose other button pictures ("button_pictures": 0 those of the controller, 1 the game's own, then button_names::Style)
void set_asked(const button_names::Pad& pad);  // the question about it is answered

// The name of the button or key that does it, on what the player uses now; empty if nothing does.
std::string in_use(int function);
std::string settings_in_use();

}  // namespace desktop::controls
