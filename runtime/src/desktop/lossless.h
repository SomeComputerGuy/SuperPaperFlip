// The frame rate, and Lossless Scaling's frame generation with the shaders of the player's own Lossless.dll, a copy of which lies in the data folder.
#pragma once
#include <optional>
#include <string>

#include "../ui/settings_view.h"

namespace desktop::lossless {

void use(const std::string& data);
bool running();     // pictures are calculated in between
int fps();          // that are shown, with them
void apply();       // the display or a setting is another one
std::optional<ui::Row> rate_row();  // nothing when there is no choice
ui::Row row();
std::string trouble();  // once, while the game runs: the text that says why Lossless Scaling could not begin, or nothing
std::string name();  // of the rate in use, empty at 60
void dropped(const std::string& file);  // onto the menu

}  // namespace desktop::lossless
