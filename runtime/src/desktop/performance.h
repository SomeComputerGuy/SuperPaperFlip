// The performance line over the game: what it says, and its page in the settings.
#pragma once
#include <string>

#include "../ui/settings_view.h"

namespace desktop::performance {

bool shown();
std::string line();  // now; once a second
void restart();      // the average begins again
ui::Row row();

}  // namespace desktop::performance
