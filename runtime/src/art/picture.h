// The game's pictures: textures in TPL files, and files packed into an archive.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "bytes.h"

namespace art {

struct Picture {
    int w = 0, h = 0;
    std::vector<uint32_t> pixels;  // red in the lowest byte; the colours are not multiplied with the alpha
    bool repeat_s = false, repeat_t = false;
    std::vector<std::vector<uint32_t>> smaller;  // its smaller levels, each half as large as the one before (at least 1)
    uint64_t texture = 0;  // gx::TextureName::texture
    int id = 0;  // its number among those of a Studio (look.h)
};

constexpr int kMostSide = 1024;

// how many pictures a TPL file has; 0: it is none
uint32_t pictures(const Bytes& tpl);
// one of them; false: it is damaged
bool picture(const Bytes& tpl, uint32_t index, Picture& out);

// The picture with this name (gx::TextureName::texture) as the app has redrawn it, at most `most` times as large; false: it has none.
using Larger = std::function<bool(uint64_t texture, int most, Picture& out)>;
// the same as picture(), from `larger` if it is there. Its names and whether it repeats stay those of the game's own.
bool picture(const Bytes& tpl, uint32_t index, const Larger& larger, int most, Picture& out);

// `times` as large with sharp edges
Picture enlarged(const Picture& p, int times);

// all TPL files of an archive (U8)
std::vector<Bytes> packed_pictures(const Bytes& archive, int deep = 1);  // also those of archives in it, so many levels down
// the file `path` of an archive (U8); empty: it is not in there
Bytes packed_file(const Bytes& archive, const std::string& path);

}  // namespace art
