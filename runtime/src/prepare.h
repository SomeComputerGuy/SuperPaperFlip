// What is made once on this device: first the game's compiled code (recomp/build_code.h), without which it can't start, then its
// pictures redrawn larger (redraw/make_pictures.h), without which it shows its own.
#pragma once
#include <string>

#include "game.h"

namespace preparing {

bool ready(const game::Game& game);     // the code
bool complete(const game::Game& game);  // and the pictures, as far as this device can and the player wants them
void want_pictures(bool on);
bool try_pictures_again();  // the next run() tries what failed before, too; false: that could not be written down
// Makes what is missing; takes minutes. "" or why not: the name of a text. If draws(), that is about the pictures, and the game can start; it is the name
// of a text then, too, or "space <bytes needed> <bytes free>" if the storage has no room for them.
// "" as well if it was cancelled at the pictures.
std::string run(const game::Game& game);
bool draws();     // run() has come to the pictures, or ended there
unsigned done();  // of 10000, of the code or of the pictures
// ends run(), until the next allow()
void cancel();
void allow();
bool cancelled();

}  // namespace preparing
