// The seam between the app and the game: where the parts that know the console come in.
#pragma once
#include <functional>
#include <memory>
#include <string>

#include "recomp/compile.h"

namespace disc { class Partition; }

namespace game {

struct Game {
    virtual ~Game() = default;
    // the program loader: fills in the program for the recompiler (recomp/program.h)
    virtual const recomp::Source& source() const = 0;
    // which one it is, for the logs: the disc's ID and revision
    virtual std::string version() const = 0;
    // the player's copy, for the music of the pages (setup_songs.h)
    virtual std::shared_ptr<disc::Partition> disc() const = 0;
    // Opens that copy once more, from `path` as open() does, and reads it from there on: its drive was gone, and what was open before stays
    // dead. "": done; else the name of a text. While the game runs, and not on its thread.
    virtual std::string renew(const std::string& path) = 0;
    // the console below the game (system/system.h); the game's code is loaded
    virtual void prepare() = 0;
    // starts the game's first thread and draws its pictures (live.h) until stop(); on the render thread
    virtual void run() = 0;
    // holds the game when the app ends (a save being written is finished first)
    virtual void stop() = 0;
};

// The disc reader: opens the player's copy of the game. nullptr: it can't be played, and `why` is
// the name of the text that tells the player (android/app/src/main/res/values/strings.xml), or "space <bytes needed> <bytes free>"; `file` is what it names.
// `stopped`: asked while an archive is unpacked; true ends it.
std::unique_ptr<Game> open(const std::string& path, std::string& why, std::string* file = nullptr, const std::function<bool()>& stopped = nullptr);

// A copy whose program somebody has changed, but which fits one of the known versions: open() says "game_changed", and changed() is
// the number of that program ("" after an original one was opened). After accept() with it, at any start, open() opens it. By one thread at a time.
std::string changed();
void accept(const std::string& program);

// loads the prepared code (config::code_dir), starts the renderer and then the game, and returns when it has ended
void boot(Game& game);

}  // namespace game
