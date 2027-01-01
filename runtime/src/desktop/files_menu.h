// Back up, Restore and the saves from before, as pages of the options (Backup.java on Android)
#pragma once
#include <vector>

#include "../ui/settings_view.h"
#include "errands.h"

namespace desktop::files_menu {

std::vector<ui::Row> rows();
// errands.h; it is shown while they wait for a drive
void look(Errands::Read read);
void work(const char* status, Errands::Change change, bool can_stop = false);
bool stopped();
bool working();  // files are being changed: the program should not end yet
void stop();     // it ends
void tick();
void reset();

}  // namespace desktop::files_menu
