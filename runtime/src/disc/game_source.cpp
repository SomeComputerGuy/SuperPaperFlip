#include "game_source.h"

#include "../recomp/program.h"
#include "../recomp/wii_program.h"
#include "crypto.h"
#include "image.h"

namespace disc {
namespace {

bool read_program(const Image& image, wii::Bytes& main, wii::Bytes& module, std::string& err) {
    if (image.game_id().compare(0, 3, "R8P") != 0) return err = "another game: " + image.game_id(), false;
    if (!image.main_program(main, err) || !image.file("rel/relF.bin", module, err)) return false;
    return !module.empty() || (err = "rel/relF.bin is empty", false);
}

}  // namespace

bool open_source(const std::string& given, const std::string& work, recomp::Source& out, std::string& err) {
    std::string path = given;
    const auto image = open_any(path, work, err);
    wii::Bytes main, module;
    if (!image || !read_program(*image, main, module, err)) return false;
    std::string id;
    for (const wii::Bytes* b : {&main, &module}) {
        uint8_t sum[20];
        sha1(b->data(), b->size(), sum);
        for (uint8_t x : sum) id += "0123456789abcdef"[x >> 4], id += "0123456789abcdef"[x & 15];
    }
    out.path = path;
    out.id = id;
    out.load = [path](recomp::Program& program, std::string& why) {
        const auto again = Image::open(path, why);
        wii::Bytes a, b;
        return again && read_program(*again, a, b, why) && wii::load_program(a, b, program, why) && program.discover(why);
    };
    return true;
}

}  // namespace disc
