#include "game_source.h"

#include <filesystem>

#include "image.h"

namespace disc {

std::unique_ptr<Partition> open_game(std::string& path, const std::string& work, std::string& err, bool& other, std::string* incomplete, const std::function<bool()>& stopped, std::string* why) {
    std::unique_ptr<Partition> disc;
    std::unique_ptr<Image> image;
    std::string id(3, 0);
    if (std::error_code e; std::filesystem::exists(path + "/sys/boot.bin", e)) {
        disc = open_folder(path, err, incomplete);
        if (!disc) return nullptr;
        disc->read(0, (uint32_t)id.size(), (uint8_t*)id.data());
    } else {
        image = open_any(path, work, err, stopped, why);
        if (!image) return nullptr;
        id = image->game_id();
    }
    other = id.compare(0, 3, "R8P") != 0;
    if (other) return err = "another game", nullptr;
    return disc ? std::move(disc) : image->partition(err);
}

bool read_program(Partition& disc, std::vector<uint8_t>& main, std::vector<uint8_t>& module, std::string& err) {
    return (disc.file("/main.dol", main) && disc.file("rel/relF.bin", module) && !main.empty() && !module.empty()) || (err = "its program can't be read", false);
}

}  // namespace disc
