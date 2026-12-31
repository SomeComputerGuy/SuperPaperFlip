#include "places.h"

#include <SDL3/SDL.h>

#include <cstdlib>
#include <cstring>

namespace desktop::places {
namespace {

namespace fs = std::filesystem;

fs::path program_folder() {
    const char* base = SDL_GetBasePath();
    const fs::path at = fs::path(base ? base : ".");
    return at.has_filename() ? at : at.parent_path();
}

fs::path beside_program() {
    const fs::path at = program_folder();
#ifdef __linux__
    if (const fs::path image = app_image(); !image.empty()) return image.parent_path();
#elif defined(__APPLE__)
    if (const fs::path bundle = at.parent_path().parent_path(); bundle.extension() == ".app") return bundle.parent_path();
#endif
    return at;
}

}  // namespace

fs::path app_image() {
    const char *image = getenv("APPIMAGE"), *mount = getenv("APPDIR");
    return image && mount && *mount && *program_folder().lexically_relative(mount).begin() != ".." ? fs::path(image) : fs::path();
}

bool by_launcher() {
    const char* set = getenv("RECOMPLAUNCHER");
    return set && !strcmp(set, "1");
}

const fs::path& portable() {
    static const fs::path found = [] {
        if (const char* data = getenv("RECOMPLAUNCHER_DATA"); by_launcher() && data && *data) return fs::path(data);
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
