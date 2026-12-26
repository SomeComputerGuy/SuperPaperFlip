#pragma once
#include <memory>

#include "../disc/partition.h"

namespace desktop::menu_audio {

bool has_music(const disc::Partition& disc);
bool setup_music_on();
// plays the game's music if the player wants it; without a disc it fades out
void setup_music(const std::shared_ptr<disc::Partition>& disc);
void toggle_setup_music(const std::shared_ptr<disc::Partition>& disc);
void end();

}  // namespace desktop::menu_audio
