#include "files.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace fs = std::filesystem;

namespace disc {
namespace {

// The names nod looks for (split.rs): GAME.iso.1, GAME.part2.iso, GAME.wbf1. The first of these ways that finds one counts.
std::vector<fs::path> more_parts(const fs::path& image) {
    const std::string name = image.filename().string(), ending = image.extension().string();
    std::string stem = image.stem().string();
    if (const size_t part = stem.rfind(".part"); part != stem.npos && part + 5 < stem.size() && stem.find_first_not_of("0123456789", part + 5) == stem.npos) stem.resize(part);
    const auto number = [&](int way, int i) {
        const std::string n = std::to_string(i);
        return fs::path(way == 0 ? name + "." + n : way == 1 ? stem + ".part" + n + (ending.empty() ? ".iso" : ending) : name.substr(0, name.size() - 1) + n);
    };
    std::vector<fs::path> found;
    std::error_code e;
    for (int way = 0; way < 3 && found.empty(); way++)
        for (int i = 1;; i++) {
            const fs::path other = number(way, i);
            if (other == image.filename()) continue;
            if (!fs::is_regular_file(image.parent_path() / other, e)) break;
            found.push_back(other);
        }
    return found;
}

const fs::path kKey = fs::path("code") / "htk.bin";

fs::path nfs_part(int i) {
    char name[32];
    snprintf(name, sizeof name, "hif_%06d.nfs", i);
    return name;
}

}  // namespace

Files files_of(const fs::path& chosen) {
    const fs::path game = chosen.has_filename() ? chosen : chosen.parent_path();
    Files out;
    std::error_code e;
    std::string ending = game.extension().string();
    std::transform(ending.begin(), ending.end(), ending.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c; });
    const bool folder = fs::is_directory(game, e);
    if (!folder && ending != ".nfs") {
        out.folder = game.parent_path();
        out.game = game.filename();
        out.files = more_parts(game);
        out.files.insert(out.files.begin(), out.game);
        return out.whole = true, out;
    }
    const auto add = [&](const fs::path& file) {
        if (std::error_code f; fs::is_regular_file(out.folder / file, f)) return out.files.push_back(file), true;
        return false;
    };
    // what nod opens of a Wii U title (nfs.rs)
    const fs::path images = !folder ? game.parent_path() : fs::exists(game / "content" / nfs_part(0), e) ? game / "content" : game;
    if (fs::exists(images / nfs_part(0), e)) {
        const bool title = images.filename() == "content" || fs::exists(images.parent_path() / kKey, e);
        out.folder = title ? images.parent_path() : images;
        const fs::path at = title ? images.filename() : fs::path();
        for (int i = 0; add(at / nfs_part(i)); i++) {}
        if (!title || !add(kKey)) add(at / kKey.filename());
        out.whole = true;
    } else {
        out.folder = game;
        add("tmd.bin");
        for (const char* part : {"files", "sys"}) {
            fs::recursive_directory_iterator it(game / part, fs::directory_options::follow_directory_symlink, e), end;
            for (; !e && it != end; it.increment(e)) add(it->path().lexically_relative(game));
            if (e) break;
        }
        out.whole = !e;
    }
    out.game = game.lexically_relative(out.folder);
    if (out.game == ".") out.game.clear();
    std::sort(out.files.begin(), out.files.end());
    return out;
}

}  // namespace disc
