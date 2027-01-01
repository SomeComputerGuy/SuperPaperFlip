#pragma once
#include <memory>

#include "../disc/partition.h"
#include "../ui/settings_view.h"

namespace desktop::menu_audio {

bool has_music(const disc::Partition& disc);
bool setup_music_on();
// plays the game's music if the player wants it; without a disc it fades out
void setup_music(const std::shared_ptr<disc::Partition>& disc);
void setup_music_step(bool forward);  // as setup_songs::step()
void toggle_setup_music(const std::shared_ptr<disc::Partition>& disc);
// of the options over the game
void prepare(std::shared_ptr<disc::Partition> disc);
void play(ui::Sound sound);
void music(bool on);  // the game's title song, if the player wants it
bool menu_music_on();
void toggle_menu_music();
void set_boost(int db);
void set_volume(int percent);
void set_music_volume(int percent);
void set_muted(bool on);
void end();

}  // namespace desktop::menu_audio
