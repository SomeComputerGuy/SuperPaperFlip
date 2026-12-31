// Notes over the running game.
#pragma once
#include <SDL3/SDL.h>

#include <string>

namespace desktop::overlay {

void tick();
void hide();
void say(const std::string& words);  // for a moment
bool offers();                       // "Find the best settings", now
bool event(const SDL_Event& e);      // true: a click on that offer
void settings_opened();              // by the player, who needs no hint for it then

}  // namespace desktop::overlay
