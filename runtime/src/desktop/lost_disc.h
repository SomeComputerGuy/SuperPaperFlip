// The player's copy of the game can't be read any more, because its drive is gone: the game stands still, and this asks what to do.
#pragma once
#include "../game.h"
#include "stage.h"

namespace desktop::lost_disc {

void use(game::Game& game);
bool wants();                 // it has something to ask
void ask();                   // in the menu, which is open with nothing else
void tick();                  // while the menu is open
bool at_start(Stage& stage);  // while the start page is in front. false: the player quits

}  // namespace desktop::lost_disc
