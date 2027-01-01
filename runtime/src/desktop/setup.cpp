#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <memory>

#include "../backup.h"
#include "../runtime.h"
#include "../ui/texts.h"
#include "options.h"
#include "places.h"
#include "stage.h"

namespace desktop {
namespace {

// The system's window for choosing a file; "": none was chosen. false: there is no such window.
bool choose(Stage& stage, const ui::SetupPage& page, std::string& file) {
    struct Choice {
        std::atomic<bool> done{false};
        bool window = true;
        std::string file;
    };
    // shared: the system may answer after this has ended
    const auto choice = std::make_shared<Choice>();
    SDL_ShowOpenFileDialog([](void* data, const char* const* files, int) {
        const std::unique_ptr<std::shared_ptr<Choice>> to(static_cast<std::shared_ptr<Choice>*>(data));
        if (!files) (*to)->window = false, LOG("[setup] no window for choosing a file: %s", SDL_GetError());
        else if (*files) (*to)->file = *files;
        (*to)->done = true;
    }, new std::shared_ptr<Choice>(choice), nullptr, nullptr, 0, nullptr, false);
    while (!choice->done && stage.wait(page)) {}
    file = choice->done ? choice->file : "";
    return !choice->done || choice->window;
}

#ifdef __linux__
std::string no_window() {
    const char* image = getenv("APPIMAGE");
    std::error_code e;
    const std::string program = image ? image : std::filesystem::read_symlink("/proc/self/exe", e).string();
    return ui::text("pc_no_file_window", {"\"" + program + "\" game.rvz"});
}
#endif

}  // namespace

std::unique_ptr<game::Game> setup(Stage& stage, const std::string& given) {
    using ui::Button;
    using ui::text;
    constexpr const char *kGame = "game", *kAccepted = "game_accepted";  // the options that keep the place of the player's copy, and which changed program may run
    std::string path = given.empty() ? options::word(kGame) : given, accepted;
    for (;;) {
        ui::SetupPage page;
        page.info = text("setup_welcome");
        if (!path.empty()) {
            std::string why, file;
            game::accept(accepted.empty() ? options::word(kAccepted) : accepted);
            auto opened = game::open(path, why, &file);
            if (opened && !accepted.empty()) {
                backup::play(opened->version().substr(0, 4));
                if (backup::keep_save()) options::set(kAccepted, accepted);
                else opened.reset(), why = "save_not_kept", file = std::filesystem::path(path).filename().string();
            }
            if (opened && game::changed().empty()) options::forget(kAccepted);  // the next time with a changed copy the save from then is kept, too
            accepted.clear();
            if (opened) {
                options::set(kGame, path);
                return opened;
            }
            if (why == "game_changed") {
                file = std::filesystem::path(path).filename().string();
                ui::Dialog d;
                d.title = text("game_changed_title");
                d.text = text(why, {file});
                d.buttons = {{text("opt_cancel"), Button::Cancel}, {text("load_anyway"), Button::Red}};
                if (!stage.windowless() && stage.ask(d) == 1) {
                    accepted = game::changed();
                    continue;
                }
            }
            page.words = path + "\n" + text(why, {file});
            page.problem = true;
        }
        if (places::from_hidden_copy()) page.info += "\n\n" + text("portable_hidden");
        if (stage.windowless()) page.words = "wrong-input game " + page.words;
        page.buttons = {{text("menu_about"), Button::Normal}, {text("opt_quit"), Button::Normal}, {text("setup_choose"), Button::Main}};
        for (;;) {
            const int pressed = stage.ask(page, true);
            if (pressed == 1 || pressed == Stage::kClosed) return nullptr;
            if (pressed == 0 && stage.ask(about()) == Stage::kClosed) return nullptr;
            if (pressed == Stage::kDropped) {
                path = stage.dropped();
                if (!places::out_of_reach(path)) break;
                page.words = text("pc_out_of_reach", {path});
                page.problem = true;
                path.clear();
            }
            if (pressed != 2) continue;
            [[maybe_unused]] const bool window = choose(stage, page, path);
            if (!path.empty()) break;
#ifdef __linux__
            if (!window) page.words = no_window(), page.problem = true, LOG("[setup] %s", page.words.c_str());
#endif
        }
    }
}

}  // namespace desktop
