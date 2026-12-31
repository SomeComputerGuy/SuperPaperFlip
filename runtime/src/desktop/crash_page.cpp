#include "crash_page.h"

#include <filesystem>

#include "../build_info.h"
#include "../ui/texts.h"
#include "file_check.h"
#include "options.h"
#include "profiles.h"

namespace desktop {
namespace {

constexpr const char* kSeen = "start_crash_seen";

std::string newest_log(const std::string& folder) {
    std::string newest = options::word(kSeen), found;
    std::error_code e;
    for (std::filesystem::directory_iterator it(folder, e), end; !e && it != end; it.increment(e)) {
        const std::string name = it->path().filename().string();
        if (!name.starts_with("superpaperflip_") || !name.ends_with(".log") || name <= newest) continue;
        newest = name;
        found = it->path().string();
    }
    if (!found.empty()) options::set(kSeen, newest);
    return found;
}

}  // namespace

bool tell_of_crash(Stage& stage, const windows::Options& options, const std::string& logs, const std::string& game) {
    const std::string log = newest_log(logs);
    if (log.empty() || (!stage.is_open() && !stage.open(options))) return true;
    ui::Dialog question;
    question.title = ui::text("crash_title");
    question.text = ui::text("pc_crash_text", {log}) + "\n\n" + ui::text("crash_reset_text");
    question.buttons = {{ui::text("crash_start_game"), ui::Button::Main}, {ui::text("crash_safe_mode")}, {ui::text("crash_reset")}, {ui::text("opt_check_game")}, {ui::text("crash_github")}, {ui::text("opt_quit"), ui::Button::Red}};
    question.cancel = 0;
    for (;;) {
        const int chosen = stage.ask(question);
        if (chosen == Stage::kClosed || chosen == 5) return false;
        if (chosen == 0) return true;
        if (chosen == 1) return options::be_plain(), true;
        if (chosen == 2) return profiles::reset_picture(), true;
        if (chosen == 3) {
            if (!file_check::ask(stage, game)) return false;
            question.first = 3;
            continue;
        }
        const std::string address = "https://github.com/SomeComputerGuy/superpaperflip/issues/new?title=Crash%20on%20" + std::string(SDL_GetPlatform()) + "%20(" + build::version() + ")";
        SDL_OpenURL(address.c_str());
        question.first = 4;
    }
}

}  // namespace desktop
