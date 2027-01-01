#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "../folders.h"
#include "stage.h"

namespace desktop::places {

bool by_launcher();  // RecompLauncher started this program and brings its new versions
const std::filesystem::path& portable();
std::filesystem::path app_image();  // the AppImage this program runs from, or nothing
bool from_hidden_copy();
bool in_flatpak();
bool out_of_reach(const std::filesystem::path& file);  // a file dropped on the window of a Flatpak can be one it may not see

// The folders of the save files, the save states and the settings, which may be the player's own.
folders::Places& all();
std::filesystem::path unfinished_backup();  // names the one that is being written (backup.h)
std::string shown(const std::filesystem::path& path);
bool to_copy(const std::filesystem::path& game);  // one on a network drive, which is not to be needed at every start. Asks the drive
std::string label(folders::Kind kind);
std::string day(int64_t at);
// Stage::apart() for what the start reads or changes in them: a drive that does not answer now counts as away there, instead of being waited for
void do_not_wait();  // of this thread, from now on
template <class F> auto at_start(Stage& stage, const windows::Options& options, F work) {
    return stage.apart([work = std::move(work)]() mutable {
        do_not_wait();
        return work();
    }, options);
}
void load(const std::filesystem::path& data, const std::vector<std::filesystem::path>& closed);  // `closed`: folders that cannot be chosen. Touches none of the player's folders
bool wait(Stage& stage, const windows::Options& options);  // for the drives they are on, a while. false: the window was closed
bool lock();  // any thread. false: another copy of the program uses one of them
bool reachable(Stage& stage, const windows::Options& options);  // asks for a drive that is not there. false: the player quits
bool change(Stage& stage, const windows::Options& options);     // the change that waits for this start. false: the player quits

}  // namespace desktop::places
