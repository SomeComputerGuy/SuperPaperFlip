// Backups: one zip file with the game's save files, the save states and the settings, or the files themselves; and the save
// files from before, which stay beside those of the game.
// The game holds its save files in memory while it runs. So a restored save waits in a folder of its own, whole and checked, and
// takes the place of the one there at the next start (finish).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "system/save_file.h"

namespace backup {

// `settings`: the name of the app's settings in the zip file
void use(const std::string& saves, const std::string& states, const std::string& settings);
void play(const std::string& game);  // "R8PE", as the folder of its save files is called
const std::string& playing();

struct Parts {
    bool save = false, states = false, settings = false;
    bool any() const { return save || states || settings; }
};
Parts there();  // without the settings
uint64_t states_size();

// Errors are names of texts (android/app/src/main/res/values/strings.xml), "" is none.
// `file` is open for writing and stays open. `settings`: the file with them.
std::string write(int file, const Parts& parts, const std::string& settings);

struct File {
    std::string name;
    int fd;  // stays open
};
struct Found {
    Parts parts;
    std::vector<int> slots;    // of the save states
    std::vector<int> damaged;  // of the game's files, 1 to 4: they stay out
    std::string other;         // the save is from this version of the game: "R8PP"
    std::string error;
};
// Each puts what it finds into a folder of its own, for restore().
Found read(const std::vector<File>& files);
Found read_folder(const std::string& folder);  // of Dolphin, or of an SD card, or one above it
Found read_kept(const std::string& id);
std::string settings_file();  // those that were found
// Restoring is all or nothing: restore() puts the files beside those in use, the caller takes over the settings, and settle()
// ends it. good: the save states are in use from then on, the save comes at the next start. Otherwise all of it is withdrawn.
// `refused`: the texts about the save states that stay out.
std::string restore(const Parts& parts, std::vector<std::string>& refused);
std::string settle(bool good);
void forget();

struct Kept {
    std::string id;
    int64_t saved = 0;     // seconds since 1970
    bool whole = false;    // all files from before a restore; otherwise one file from before the game saved it again
    struct Of { int file; console::save_file::Look look; };  // file: 1 to 4
    std::vector<Of> files;
};
std::vector<Kept> kept();  // the newest first

// Before the game runs. After an error the save from before is still there.
std::string finish();

// The file for a backup when the player chose this name. asks: that file is there, and the system's window asked about another name.
struct Target {
    std::string file;
    bool asks;
};
Target target(const std::string& chosen);

}  // namespace backup
