// The texts on computers, as the program reads them out of Android's files and its own.
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#include "ui/assets.h"
#include "ui/texts.h"

namespace ui {
std::string_view asset(const std::string& name) {
    static std::map<std::string, std::string> all;
    const auto [at, fresh] = all.try_emplace(name);
    if (fresh) {
        std::ifstream file((name.ends_with("/strings.xml") ? TEXTS_OF_ANDROID : TEXTS_OF_COMPUTERS) + name, std::ios::binary);
        at->second.assign(std::istreambuf_iterator<char>(file), {});
    }
    return at->second;
}
}  // namespace ui

void texts(void (*check)(bool ok, const char* what)) {
    bool all = true, others = true;
    std::map<std::string, std::string> english;
    for (const char* language : {"en", "de", "es", "fr", "it", "ja", "nl", "pt", "ru"}) {
        ui::use_language(language);
        size_t translated = 0;
        for (const char* file : {"values/strings.xml", "values/desktop.xml"}) {
            const std::string_view x = ui::asset(file), start = "<string name=\"";
            for (size_t at = 0; (at = x.find(start, at)) != x.npos;) {
                at += start.size();
                const std::string name(x.substr(at, x.find('"', at) - at)), text = ui::text(name);
                all &= !text.empty() && text != name;
                if (english.emplace(name, text).first->second != text) ++translated;
            }
        }
        others &= language == std::string("en") || translated > english.size() * 3 / 4;
    }
    check(all && english.size() > 500, "every text is there in every language");
    check(others, "and translated");
    ui::use_language("en");
    check(ui::text("disc_lost_title") == "The game's file can't be read" && ui::text("fg_error", {"X"}).find('X') != std::string::npos, "a text is what its file says, with its value");
}
