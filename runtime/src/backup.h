// Backups: one zip file with the game's save files, the save states and the settings, or the files themselves; and the save
// files from before, which stay beside those of the game.
// A restore changes all that the player chose, or nothing. All of it is first put on the device beside what is in use, with a list
// (in the folder "restoring" of the save files). One new name for that folder, "restored", makes it valid: from then on it is
// carried on until it is done, also at the next start. What goes wrong then gives the folder its first name again, and all is put
// back, also at the next start. The game holds its save files in memory while it runs: a restored save takes its place at the
// next start, and until then the save states and settings from before are kept.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "system/save_file.h"

namespace backup {

// `settings`: the name of the app's settings in the zip file. `take`: replaces them by those in a file. When it returns false they
// are those from before.
void use(const std::string& saves, const std::string& states, const std::string& settings, std::function<bool(const std::string& file)> take);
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
// The same to a place in the file system: beside `file` first, which it replaces when it is whole. `note` names it meanwhile, for
// remove_unfinished() at the next start.
std::string write_to(const std::string& file, const Parts& parts, const std::string& settings, const std::string& note);
void remove_unfinished(const std::string& note);
// For a document that can only be written where it is: whether a backup of this size has room there in place of the present one
// (true when the system does not say), and a whole backup copied over it.
bool has_room(int file, uint64_t size);
bool copy_over(int whole, int file);

struct File {
    std::string name;
    int fd;  // stays open. Below 0: it cannot be read
};
struct Found {
    Parts parts;
    std::vector<int> slots;    // of the save states
    std::vector<int> damaged;  // of the game's files, 1 to 4: they stay out
    std::string other;         // the save is from this version of the game: "R8PP"
    std::vector<std::string> unread;  // names of other files that cannot be read: they stay out as well
    std::string error;

    // for the player: with an error only the other files, as the error is about those of the game
    std::string left_out() const;
};
// Each puts what it finds into a folder of its own, for restore().
using Stopped = std::function<bool()>;  // true: the player does not wait for the rest
Found read(const std::vector<File>& files, const Stopped& stopped = nullptr);
Found read_folder(const std::string& folder, const Stopped& stopped = nullptr);  // of Dolphin, or of an SD card, or one above it
Found read_kept(const std::string& id);
// restore() puts it beside what is in use, settle() makes it so: at once for the save states and settings, at the next start for
// the save. After an error of either all is as it was, except after "restore_not_ended": then the next start completes it or puts
// all back, the settings as well: whoever calls these lets the player do nothing but restart.
// `refused`: the texts about the save states that stay out. `settings`: a file with the present ones, if they are restored.
std::string restore(const Parts& parts, const std::string& settings, std::vector<std::string>& refused);
std::string settle();
void forget();

struct Kept {
    std::string id;
    int64_t saved = 0;     // seconds since 1970
    bool whole = false;    // all files from before a restore; otherwise one file from before the game saved it again
    struct Of { int file; console::save_file::Look look; };  // file: 1 to 4
    std::vector<Of> files;
};
std::vector<Kept> kept();  // the newest first
bool keep_save();          // all files of the game that plays as they are now, among the earlier saves; true also if there are none, or they are there already
int free_file();           // 1 to 4, the first of the game's files without a save; 0: there is none

// Before the game runs: ends a restore, or puts back what one that failed has changed, and removes what is left of it.
std::string finish();

// The file for a backup when the player chose this name. asks: that file is there, and the system's window asked about another name.
struct Target {
    std::string file;
    bool asks;
};
Target target(const std::string& chosen);

}  // namespace backup
