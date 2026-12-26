#include "../ui/texts.h"
#include "places.h"
#include "stage.h"

namespace desktop {

std::unique_ptr<game::Game> setup(Stage& stage, const std::string& path) {
    using ui::Button;
    using ui::text;
    ui::SetupPage page;
    page.words = text("no_game_support");
    if (!path.empty()) {
        std::string why;
        if (auto opened = game::open(path, why)) return opened;
        page.words = path + "\n" + text(why);
        page.problem = true;
    }
    if (places::from_hidden_copy()) page.info = text("portable_hidden");
    page.buttons = {{text("menu_about"), Button::Normal}, {text("opt_quit"), Button::Main}};
    while (stage.ask(page) == 0)
        if (stage.ask(about()) == Stage::kClosed) break;
    return nullptr;
}

}  // namespace desktop
