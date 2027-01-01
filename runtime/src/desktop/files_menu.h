// Back up, Restore and the saves from before, as pages of the options (Backup.java on Android)
#pragma once
#include <functional>
#include <vector>

#include "../ui/settings_view.h"

namespace desktop::files_menu {

std::vector<ui::Row> rows();
// `job` runs on a thread of its own, behind a dialog; what it returns runs when it has ended.
void work(const char* status, std::function<std::function<void()>()> job, bool can_stop = false);
void look(std::function<std::function<void()>()> job);  // one that changes nothing: the player need not wait for its drive
void after(std::function<void()> then);  // now, or when the job that the player has stopped is over
void tick();
void reset();

}  // namespace desktop::files_menu
