#pragma once
#include <filesystem>
#include <vector>

namespace disc {

// The player's copy of the game as the files it is made of, for copying it: an image can be split, and one of a Wii U title needs the
// key beside it. All are below `folder`; `game`, below it too, is what game::open() takes (empty: the folder itself).
struct Files {
    std::filesystem::path folder, game;
    std::vector<std::filesystem::path> files;
    bool whole = false;  // false: the folder could not be read to its end
};
Files files_of(const std::filesystem::path& game);

}  // namespace disc
