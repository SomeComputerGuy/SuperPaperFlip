#include <cstdio>

#include "../prepare.h"
#include "../ui/texts.h"
#include "stage.h"

namespace desktop {

namespace {

bool try_again(Stage& stage, const std::string& why) {
    ui::SetupPage page;
    page.words = why;
    page.problem = true;
    page.info = ui::text("compile_info");
    page.buttons = {{ui::text("opt_quit"), ui::Button::Cancel}, {ui::text("compile_continue"), ui::Button::Main}};
    return stage.ask(page) == 1;
}

}  // namespace

bool prepare(Stage& stage, const windows::Options& options, const game::Game& game) {
    if (preparing::ready(game)) return true;
    if (!stage.open(options)) {
        fprintf(stderr, "superpaperflip: %s\n", SDL_GetError());
        return false;
    }
    for (;;) {
        preparing::allow();
        std::string error;
        bool finished = false;
        ui::SetupPage page;
        page.status = ui::text("compile_running");
        const Stage::Work result = stage.work(page, {ui::text("compile_info"), ui::text("compile_stop_title"), ui::text("compile_stop_text"),
            [] { return preparing::done() / 10000.0f; },
            [&] {
                error = preparing::run(game);
                finished = error.empty();
            }, preparing::cancel, game.disc()});
        if (finished && result == Stage::Work::Done) return true;
        if (result == Stage::Work::Closed) return false;
        if (!try_again(stage, ui::text(result == Stage::Work::Cancelled ? "compile_cancelled" : "compile_failed", {error}))) return false;
    }
}

}  // namespace desktop
