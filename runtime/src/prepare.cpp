#include "prepare.h"

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

#include "disc/partition.h"
#include "recomp/build_code.h"
#include "recomp/loader.h"
#include "redraw/make_figures.h"
#include "runtime.h"

namespace preparing {
namespace {

std::atomic<unsigned> g_figures = 0;
std::atomic<bool> g_code_ready = false;

bool code_ready(const game::Game& game) { return recomp::code_cache_ready(config::code_dir, recomp::code_cache_key(game.source(), config::code_dir)); }

std::string make_code(const game::Game& game) {
    const std::string key = recomp::code_cache_key(game.source(), config::code_dir);
    recomp::begin_code_cache(config::code_dir);
    std::vector<std::string> objects;
    std::string error = recomp::compile_code(game.source(), config::code_dir, objects);
    if (error.empty()) recomp::finish_code_cache(config::code_dir, key, objects, error);
    return error;
}

}  // namespace

bool ready(const game::Game& game) { return code_ready(game) && redraw::complete(config::figures_file(), game.version()); }

std::string run(const game::Game& game) {
    g_code_ready = code_ready(game);
    g_figures = 0;
    std::atomic<bool> stop = false;  // as the code failed
    std::thread figures([&] {
        if (!redraw::complete(config::figures_file(), game.version())) {
            const std::string error = redraw::make_figures(*game.disc(), config::figures_file(), game.version(), g_figures, [&] { return stop || recomp::g_compile_cancel; });
            if (!error.empty()) LOG("[setup] the figures' drawings: %s", error.c_str());
        }
        g_figures = 10000;
    });
    std::string error;
    if (!g_code_ready) {
        error = make_code(game);
        g_code_ready = error.empty();
        stop = !error.empty();
    }
    figures.join();
    if (error.empty() && recomp::g_compile_cancel) error = "cancelled";
    if (!error.empty()) LOG("[setup] %s", error.c_str());
    return error;
}

unsigned done() {
    const unsigned code = g_code_ready ? 10000 : recomp::g_compile_total ? recomp::g_compile_progress.load() : 0;
    return std::min(code, g_figures.load());
}

void cancel() { recomp::g_compile_cancel = true; }
void allow() { recomp::g_compile_cancel = false; }
bool cancelled() { return recomp::g_compile_cancel; }

}  // namespace preparing
