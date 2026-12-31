#pragma once
#include <SDL3/SDL.h>

#include <functional>
#include <vector>

#include "../ui/settings_view.h"
#include "button_names.h"

namespace desktop::controls_menu {

std::vector<ui::Row> rows();
void offer(const button_names::Pad& pad);  // the guide, for a new controller
void offer_lesson(SDL_JoystickID unknown);  // for one that SDL does not know (teach.h)
bool event(const SDL_Event& e);  // true: it is for the button or key that is being chosen or tried, not for the menu
void tick();
void reset();
bool sticks_shown();             // their page is open: they do not move through the menu

}  // namespace desktop::controls_menu
