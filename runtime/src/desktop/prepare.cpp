#include <cstdio>

#include "../prepare.h"
#include "../ui/texts.h"
#include "options.h"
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

// `why` some are missing. 0: play now, 1: go on with the pictures, else the window was closed
int ask_for_pictures(Stage& stage, const std::string& why) {
    ui::SetupPage page;
    page.words = ui::text("pictures_failed", {why});
    page.problem = true;
    page.info = ui::text("pictures_info");
    page.buttons = {{ui::text("pictures_play"), ui::Button::Main}, {ui::text("pictures_go_on"), ui::Button::Cancel}};
    return stage.ask(page);
}

}  // namespace

bool prepare(Stage& stage, const windows::Options& options, const game::Game& game) {
    preparing::want_pictures(options::in_use("redrawn", 1));
    if (preparing::complete(game)) return true;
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
            [] { return preparing::done() / 10000.0f; }, preparing::draws, ui::text("pictures_running"), ui::text("pictures_info"), ui::text("pictures_play"),
            [&] {
                error = preparing::run(game);
                finished = error.empty();
            }, preparing::cancel, game.disc()});
        if (result == Stage::Work::Closed) return false;
        if (preparing::draws() && !preparing::cancelled()) {
            if (finished) return true;
            if (const int answer = ask_for_pictures(stage, error); answer != 1) return answer == 0 || stage.windowless();  // the game asks again when it starts
            preparing::try_pictures_again();
            continue;
        }
        if (finished) return true;
        if (result != Stage::Work::Cancelled) options::forget("game_accepted");  // a changed copy: at the next start the player is asked again, and can choose another
        if (!try_again(stage, ui::text(result == Stage::Work::Cancelled ? "compile_cancelled" : "compile_failed", {error}))) return false;
    }
}

}  // namespace desktop
