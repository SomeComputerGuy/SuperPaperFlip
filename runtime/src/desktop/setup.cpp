#include <atomic>
#include <memory>

#include "../runtime.h"
#include "../ui/texts.h"
#include "options.h"
#include "places.h"
#include "stage.h"

namespace desktop {
namespace {

// The system's window for choosing a file; "": none was chosen.
std::string choose(Stage& stage, const ui::SetupPage& page) {
    struct Choice {
        std::atomic<bool> done{false};
        std::string file;
    };
    // shared: the system may answer after this has ended
    const auto choice = std::make_shared<Choice>();
    SDL_ShowOpenFileDialog([](void* data, const char* const* files, int) {
        const std::unique_ptr<std::shared_ptr<Choice>> to(static_cast<std::shared_ptr<Choice>*>(data));
        if (!files) LOG("[setup] no window for choosing a file: %s", SDL_GetError());
        else if (*files) (*to)->file = *files;
        (*to)->done = true;
    }, new std::shared_ptr<Choice>(choice), nullptr, nullptr, 0, nullptr, false);
    while (!choice->done && stage.wait(page)) {}
    return choice->done ? choice->file : "";
}

}  // namespace

std::unique_ptr<game::Game> setup(Stage& stage, const std::string& given) {
    using ui::Button;
    using ui::text;
    constexpr const char* kGame = "game";  // the option that keeps the place of the player's copy
    std::string path = given.empty() ? options::word(kGame) : given;
    for (;;) {
        ui::SetupPage page;
        page.info = text("setup_welcome");
        if (!path.empty()) {
            std::string why, file;
            if (auto opened = game::open(path, why, &file)) {
                options::set(kGame, path);
                return opened;
            }
            page.words = path + "\n" + text(why, {file});
            page.problem = true;
        }
        if (places::from_hidden_copy()) page.info += "\n\n" + text("portable_hidden");
        page.buttons = {{text("menu_about"), Button::Normal}, {text("opt_quit"), Button::Normal}, {text("setup_choose"), Button::Main}};
        for (;;) {
            const int pressed = stage.ask(page);
            if (pressed == 1 || pressed == Stage::kClosed) return nullptr;
            if (pressed == 0 && stage.ask(about()) == Stage::kClosed) return nullptr;
            if (pressed != 2) continue;
            path = choose(stage, page);
            if (!path.empty()) break;
        }
    }
}

}  // namespace desktop
