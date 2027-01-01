// The game on the player's copy of the disc.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "partition.h"

namespace disc {

// `path`: a disc image, an archive, which is unpacked to the folder `work` (`path` becomes the image in it, image.h), or an
// unpacked disc. nullptr: `err`; `other`: because it is another game; `incomplete`: as for open_folder(); `why`: as for open_any()
std::unique_ptr<Partition> open_game(std::string& path, const std::string& work, std::string& err, bool& other, std::string* incomplete = nullptr, const std::function<bool()>& stopped = nullptr, std::string* why = nullptr);

// The main program and the packed module.
bool read_program(Partition& disc, std::vector<uint8_t>& main, std::vector<uint8_t>& module, std::string& err);

}  // namespace disc
