// The options over the running game, which stands still meanwhile: the rows of Android's OptionsMenu.java, as far as a computer has a use for them.
#pragma once
#include <SDL3/SDL.h>

#include <functional>
#include <memory>
#include <string>

#include "../art/look.h"
#include "../game.h"

namespace desktop::menu {

enum class Wish { None, Quit, Restart };

void prepare(game::Game& game, art::Larger larger);
std::string game_version();           // "USA (R8PE01, revision 0)", empty before a game is open
void open();                          // as soon as it can
void open_with(std::function<void()> ask);  // the same, with only what this asks
void tell(const std::string& words);  // or with only these words
bool is_open();
int patience();  // ms until the next picture is due, or the controllers are to be looked at
void event(const SDL_Event& e);       // while it is open, after controls::event()
Wish tick();
void close(bool back_to_game = true);

}  // namespace desktop::menu
