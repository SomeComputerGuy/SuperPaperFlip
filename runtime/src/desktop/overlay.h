// Notes over the running game.
#pragma once
#include <string>

namespace desktop::overlay {

void tick();
void hide();
void say(const std::string& words);  // for a moment
void settings_opened();              // by the player, who needs no hint for it then

}  // namespace desktop::overlay
