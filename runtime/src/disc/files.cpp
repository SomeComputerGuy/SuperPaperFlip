#include "files.h"

#include <algorithm>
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

}  // namespace

Files files_of(const fs::path& game) {
    Files out;
    std::error_code e;
    std::string ending = game.extension().string();
    std::transform(ending.begin(), ending.end(), ending.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c; });
    const bool whole_folder = fs::is_directory(game, e);
    if (!whole_folder && ending != ".nfs") {
        out.folder = game.parent_path();
        out.game = game.filename();
        out.files = more_parts(game);
        out.files.insert(out.files.begin(), out.game);
        return out.whole = true, out;
    }
    out.folder = whole_folder ? game : game.parent_path();
    if (out.folder.filename() == "content") out.folder = out.folder.parent_path();
    out.game = game.lexically_relative(out.folder);
    if (out.game == ".") out.game.clear();
    fs::recursive_directory_iterator it(out.folder, fs::directory_options::follow_directory_symlink, e), end;
    for (; !e && it != end; it.increment(e))
        if (std::error_code f; it->is_regular_file(f)) out.files.push_back(it->path().lexically_relative(out.folder));
    out.whole = !e;
    std::sort(out.files.begin(), out.files.end());
    return out;
}

}  // namespace disc
