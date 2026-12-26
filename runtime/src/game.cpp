#include "game.h"

#include "crash_info.h"
#include "recomp/loader.h"
#include "runtime.h"
#include "vk/vk_window.h"

namespace game {

std::unique_ptr<Game> open(const std::string&, std::string& why) {
    why = "no_game_support";
    return nullptr;
}

void boot(Game& game) {
    if (!mem::init()) fatal("cannot reserve guest address space at %p", PPC_MEM_BASE);
    std::string error;
    if (!recomp::load_game_code(game.source(), config::code_dir, error)) fatal("the game's code can't be loaded: %s", error.c_str());
    mem::index_functions();
    crash_info::index_functions();
    gfx::init();
    game.start();
}

}  // namespace game
