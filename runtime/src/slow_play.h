// More than a quarter of the pictures dropped within ten seconds of play: the menus then offer "Find the best settings", once per start.
#pragma once

namespace slow_play {

bool on_picture(bool plays, int rate);  // at each picture of the game; `rate`: how many a second there should be. True while the offer stands

}  // namespace slow_play
