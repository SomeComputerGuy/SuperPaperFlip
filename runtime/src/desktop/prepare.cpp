#include <cstdio>

#include "../recomp/build_code.h"
#include "../recomp/loader.h"
#include "../runtime.h"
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

bool prepare(Stage& stage, const windows::Options& options, const game::Game& game, const std::string& code_dir) {
    const recomp::Source& source = game.source();
    const std::string key = recomp::code_cache_key(source, code_dir);
    if (recomp::code_cache_ready(code_dir, key)) return true;
    if (!stage.open(options)) {
        fprintf(stderr, "superpaperflip: %s\n", SDL_GetError());
        return false;
    }
    for (;;) {
        recomp::begin_code_cache(code_dir);
        recomp::g_compile_cancel = false;
        std::vector<std::string> objects;
        std::string error;
        bool finished = false;
        ui::SetupPage page;
        page.status = ui::text("compile_running");
        const Stage::Work result = stage.work(page, {ui::text("compile_info"), ui::text("compile_stop_title"), ui::text("compile_stop_text"),
            [] { return recomp::g_compile_total ? recomp::g_compile_progress / 10000.0f : 0; },
            [&] {
                error = recomp::compile_code(source, code_dir, objects);
                finished = error.empty() && recomp::finish_code_cache(code_dir, key, objects, error);
            }, [] { recomp::g_compile_cancel = true; }, game.disc()});
        if (finished && result == Stage::Work::Done) return true;
        if (result == Stage::Work::Closed) return false;
        if (!error.empty()) LOG("[setup] %s", error.c_str());
        if (!try_again(stage, ui::text(result == Stage::Work::Cancelled ? "compile_cancelled" : "compile_failed", {error}))) return false;
    }
}

}  // namespace desktop
