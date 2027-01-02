#include "prepare.h"

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

#include "disc/partition.h"
#include "recomp/build_code.h"
#include "recomp/compile.h"
#include "recomp/loader.h"
#include "redraw/make_pictures.h"
#include "runtime.h"

namespace preparing {
namespace {

std::atomic<unsigned> g_pictures = 0;
std::atomic<bool> g_draws = false, g_wanted = true;

std::string make_code(const game::Game& game) {
    const std::string key = recomp::code_cache_key(game.source(), config::code_dir);
    std::vector<std::string> objects;
    std::string error = recomp::compile_code(game.source(), config::code_dir, objects);
    if (error.empty()) recomp::finish_code_cache(config::code_dir, key, objects, error);
    return error;
}

bool pictures_missing(const game::Game& game) { return g_wanted && !redraw::done(config::pictures_file(), game.version()); }

}  // namespace

bool ready(const game::Game& game) {
    if (recomp::code_cache_ready(config::code_dir, recomp::code_cache_key(game.source(), config::code_dir))) return true;
    recomp::begin_code_cache(config::code_dir);  // what an older version left is of no use: its room is free before anyone asks how much there is
    return false;
}
bool complete(const game::Game& game) { return ready(game) && (!pictures_missing(game) || !redraw::no_room(config::pictures_file()).empty()); }
void want_pictures(bool on) { g_wanted = on; }
bool try_pictures_again() { return redraw::try_again(config::pictures_file()); }

std::string run(const game::Game& game) {
    g_draws = false;
    g_pictures = 0;
    if (!ready(game))
        if (const std::string error = make_code(game); !error.empty()) {
            LOG("[setup] %s", error.c_str());
            return recomp::g_compile_cancel ? "cancelled" : error.starts_with(recomp::kStorageFull) ? "why_not_written" : error.starts_with(recomp::kMemoryFull) ? "why_no_memory" : "why_ended";
        }
    if (cancelled()) return "cancelled";
    if (pictures_missing(game)) {
        g_draws = true;
        if (std::string full = redraw::no_room(config::pictures_file()); !full.empty()) return full;
        // some of the memory that is free, as much of it is the system's to use
        const redraw::Limits limits{std::clamp<uint64_t>(recomp::available_memory_bytes() / 4, 160 << 20, 800 << 20), std::clamp(std::thread::hardware_concurrency(), 2u, 9u) - 1};
        const std::string error = redraw::make_pictures(*game.disc(), config::pictures_file(), game.version(), limits, g_pictures, [] { return recomp::g_compile_cancel.load(); });
        if (!error.empty()) LOG("[setup] the pictures: %s", error.c_str());
        if (!cancelled()) return error;
    }
    return "";
}

bool draws() { return g_draws; }
unsigned done() { return g_draws ? g_pictures.load() : recomp::g_compile_total ? recomp::g_compile_progress.load() : 0; }

void cancel() { recomp::g_compile_cancel = true; }
void allow() { recomp::g_compile_cancel = false; }
bool cancelled() { return recomp::g_compile_cancel; }

}  // namespace preparing
