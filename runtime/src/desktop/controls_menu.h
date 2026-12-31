#pragma once
#include <SDL3/SDL.h>

#include <vector>

#include "../ui/settings_view.h"

namespace desktop::controls_menu {

std::vector<ui::Row> rows();
bool takes(const SDL_Event& e);  // it is for the button that is being chosen, not for the menu
void tick();
void reset();

}  // namespace desktop::controls_menu
