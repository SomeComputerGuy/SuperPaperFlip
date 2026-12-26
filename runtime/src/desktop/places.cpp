#include "places.h"

#include <SDL3/SDL.h>

#include <cstdlib>

namespace desktop::places {
namespace {

namespace fs = std::filesystem;

fs::path beside_program() {
    const char* base = SDL_GetBasePath();
    fs::path at = fs::path(base ? base : ".");
    if (!at.has_filename()) at = at.parent_path();
#ifdef __linux__
    const char *image = getenv("APPIMAGE"), *mount = getenv("APPDIR");
    if (image && mount && *mount && *at.lexically_relative(mount).begin() != "..") return fs::path(image).parent_path();
#elif defined(__APPLE__)
    if (const fs::path bundle = at.parent_path().parent_path(); bundle.extension() == ".app") return bundle.parent_path();
#endif
    return at;
}

}  // namespace

const fs::path& portable() {
    static const fs::path found = [] {
        std::error_code e;
        const fs::path at = beside_program() / "portable";
        return fs::is_directory(at, e) ? at : fs::path();
    }();
    return found;
}

bool from_hidden_copy() {
#ifdef __APPLE__
    return beside_program().string().find("/AppTranslocation/") != std::string::npos;
#else
    return false;
#endif
}

}  // namespace desktop::places
