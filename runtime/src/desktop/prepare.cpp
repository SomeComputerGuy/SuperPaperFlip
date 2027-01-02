#include <algorithm>
#include <cstdio>

#include "../prepare.h"
#include "../ui/texts.h"
#include "options.h"
#include "stage.h"

namespace desktop {

namespace {

// 1: another copy, 2: again, else the end
int try_again(Stage& stage, const std::string& why) {
    ui::SetupPage page;
    page.words = why;
    page.problem = true;
    page.info = ui::text("compile_info");
    page.buttons = {{ui::text("opt_quit"), ui::Button::Cancel}, {ui::text("setup_choose"), ui::Button::Normal}, {ui::text("compile_continue"), ui::Button::Main}};
    return stage.ask(page);
}

// for the player: the text of this name, or that there is no room (prepare.h)
std::string told(const std::string& why, const std::string& file = "") {
    unsigned long long needed, free;
    if (sscanf(why.c_str(), "space %llu %llu", &needed, &free) != 2) return ui::text(why, {file});
    const unsigned long long needs = (needed + (1 << 20) - 1) >> 20, has = free >> 20;
    return ui::text("space_text", {std::to_string(needs), std::to_string(has), std::to_string(std::max(1ull, needs - std::min(needs, has)))});
}

// `why` some are missing. 0: play now, 1: go on with the pictures, else the window was closed
int ask_for_pictures(Stage& stage, const std::string& why) {
    ui::SetupPage page;
    page.words = ui::text("pictures_failed", {told(why)});
    page.problem = true;
    page.info = ui::text("pictures_info");
    page.buttons = {{ui::text("pictures_play"), ui::Button::Main}, {ui::text("pictures_go_on"), ui::Button::Cancel}};
    return stage.ask(page);
}

}  // namespace

std::string not_opened(const std::string& why, const std::string& file) {
    return (why.starts_with("space ") ? ui::text("space_title") + ". " : "") + told(why.empty() ? "game_unreadable" : why, file);
}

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
            for (;;) {
                if (const int answer = ask_for_pictures(stage, error); answer != 1) return answer == 0 || stage.windowless();  // the game asks again when it starts
                if (preparing::try_pictures_again()) break;
                error = "why_not_written";
            }
            continue;
        }
        if (finished) return true;
        const int answer = try_again(stage, ui::text(result == Stage::Work::Cancelled ? "compile_cancelled" : "compile_failed", {ui::text(error)}));
        if (answer == 1) options::forget("game");
        if (answer != 2) return false;
    }
}

}  // namespace desktop
