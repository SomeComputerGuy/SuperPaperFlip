// The game's program from the player's copy, for the recompiler.
#pragma once
#include <string>

#include "../recomp/compile.h"

namespace disc {

// `path`: a disc image, a folder or an archive (image.h), `work`: a folder for what must be unpacked
bool open_source(const std::string& path, const std::string& work, recomp::Source& out, std::string& err);

}  // namespace disc
