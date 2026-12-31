#pragma once
#include "../ui/settings_view.h"

namespace desktop::best_menu {

ui::Row row();
ui::Row hint_row();
void offer();  // the question, over the game
void tick();
void reset();

}  // namespace desktop::best_menu
