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

// `why` they are missing, if something went wrong. 0: play now, 1: go on with the pictures, else the window was closed
int ask_for_pictures(Stage& stage, const std::string& why = "") {
    ui::SetupPage page;
    page.words = why.empty() ? ui::text("pictures_left") : ui::text("pictures_failed", {why});
    page.problem = !why.empty();
    page.info = ui::text("pictures_info");
    page.buttons = {{ui::text("pictures_play"), ui::Button::Main}, {ui::text("pictures_go_on"), ui::Button::Cancel}};
    return stage.ask(page);
}

// Nobody may be there any more: the game doesn't start by itself. false: the window was closed
bool pictures_ready(Stage& stage) {
    ui::SetupPage page;
    page.words = ui::text("pictures_ready");
    page.buttons = {{ui::text("pictures_play"), ui::Button::Main}};
    return stage.ask(page) == 0;
}

}  // namespace

bool prepare(Stage& stage, const windows::Options& options, const game::Game& game) {
    if (preparing::complete(game)) return true;
    if (!stage.open(options)) {
        fprintf(stderr, "superpaperflip: %s\n", SDL_GetError());
        return false;
    }
    if (preparing::ready(game))
        if (const int answer = ask_for_pictures(stage); answer != 1) return answer == 0;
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
            if (finished) return pictures_ready(stage);
            if (const int answer = ask_for_pictures(stage, error); answer != 1) return answer == 0;
            continue;
        }
        if (finished) return true;
        if (!try_again(stage, ui::text(result == Stage::Work::Cancelled ? "compile_cancelled" : "compile_failed", {error}))) return false;
    }
}

}  // namespace desktop
