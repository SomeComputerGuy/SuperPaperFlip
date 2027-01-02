#include <SDL3/SDL.h>
#include <dlfcn.h>

#include <cstring>
#include <filesystem>
#include <utility>

#include "../platform.h"
#include "../runtime.h"
#include "../ui/font.h"
#include "../ui/texts.h"
#include "stage.h"

namespace desktop {
namespace {

struct FontFile {
    std::string file;
    int index = 0;
};

#ifdef _WIN32
FontFile font_file(const std::string& language) {
    std::error_code e;
    const bool ja = language == "ja", ko = language == "ko";
    for (const char* name : {ja ? "YuGothM.ttc" : ko ? "malgun.ttf" : "segoeui.ttf", ja ? "meiryo.ttc" : ko ? "gulim.ttc" : "arial.ttf", ja ? "msgothic.ttc" : ko ? "batang.ttc" : "tahoma.ttf"})
        if (const std::string file = platform::font_folder() + "/" + name; std::filesystem::exists(file, e)) return {file};
    return {};
}
#elif defined(__APPLE__)
FontFile font_file(const std::string& language) {
    std::error_code e;
    const bool ko = language == "ko";
    for (const char* name : {ko ? "AppleSDGothicNeo.ttc" : language == "ja" ? "\u30D2\u30E9\u30AE\u30CE\u89D2\u30B4\u30B7\u30C3\u30AF W3.ttc" : "Helvetica.ttc", ko ? "Supplemental/AppleGothic.ttf" : language == "ja" ? "Supplemental/Arial Unicode.ttf" : "Supplemental/Arial.ttf"})
        if (const std::string file = std::string("/System/Library/Fonts/") + name; std::filesystem::exists(file, e)) return {file};
    return {};
}
#else
FontFile font_file(const std::string& language) {
    FontFile found;
    void* lib = dlopen("libfontconfig.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return found;
    const auto parse = (void* (*)(const char*))dlsym(lib, "FcNameParse");
    const auto substitute = (int (*)(void*, void*, int))dlsym(lib, "FcConfigSubstitute");
    const auto defaults = (void (*)(void*))dlsym(lib, "FcDefaultSubstitute");
    const auto match = (void* (*)(void*, void*, int*))dlsym(lib, "FcFontMatch");
    const auto string = (int (*)(void*, const char*, int, char**))dlsym(lib, "FcPatternGetString");
    const auto integer = (int (*)(void*, const char*, int, int*))dlsym(lib, "FcPatternGetInteger");
    const auto destroy = (void (*)(void*))dlsym(lib, "FcPatternDestroy");
    if (!parse || !substitute || !defaults || !match || !string || !integer || !destroy) return found;
    void* wanted = parse(("sans-serif:scalable=true:lang=" + language).c_str());
    if (!wanted) return found;
    substitute(nullptr, wanted, 0);
    defaults(wanted);
    int result = 0;
    if (void* font = match(nullptr, wanted, &result)) {
        char* file = nullptr;
        if (string(font, "file", 0, &file) == 0 && file) found.file = file;
        integer(font, "index", 0, &found.index);
        destroy(font);
    }
    destroy(wanted);
    return found;
}
#endif

bool ready(const std::string& language) {
    const FontFile f = font_file(language);
    return !f.file.empty() && ui::use_system_font(f.file, f.index, ui::wide(ui::text("setup_welcome") + ui::text("work_keep_going")));
}

}  // namespace

bool can_write(const std::string& language, const std::string& words) {
    const FontFile f = font_file(language);
    return !f.file.empty() && ui::has_letters(f.file, f.index, ui::wide(words));
}

void use_texts(const std::string& chosen) {
    static std::string last = "?";
    if (std::exchange(last, chosen) == chosen) return;
    constexpr std::string_view kOffered = "en fr de it es nl pt ru ja";
    std::string language = kOffered.find(chosen) != kOffered.npos ? chosen : "", region;
    if (SDL_Locale** all = SDL_GetPreferredLocales(nullptr)) {
        for (int i = 0; all[i]; i++)
            if (strlen(all[i]->language) == 2 && kOffered.find(all[i]->language) != kOffered.npos && (language.empty() || language == all[i]->language)) {
                language = all[i]->language;
                if (all[i]->country) region = all[i]->country;
                break;
            }
        SDL_free(all);
    }
    if (language.empty()) language = "en";
    ui::use_language(language, region);
    config::language = language;
    ui::find_fonts([](const std::string& which) {
        const FontFile f = font_file(which);
        return std::pair{f.file, f.index};
    });
    if (ready(language)) return;
    LOG("[texts] no font of this system has the letters of \"%s\": English instead", language.c_str());
    ui::use_language("en", region);
    ready("en");
}

}  // namespace desktop
