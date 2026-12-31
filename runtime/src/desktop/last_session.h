// "Continue where you left off": a state when the game is left, loaded at the next start (Android's MainActivity.goOnWhereLeft).
#pragma once

namespace desktop::last_session {

void prepare();  // before the game runs
void tick();
void leave();  // once, however often it is asked
void stay();
void closed_at_start();

}  // namespace desktop::last_session
