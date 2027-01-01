// SPDX-License-Identifier: MPL-2.0
// The game's small pictures for items, Pixls and buttons, by the numbers that the game has for them.
#pragma once
#include <functional>
#include <memory>

#include "../disc/partition.h"
#include "picture.h"

namespace art {

// The files are read with the first picture that is asked for; one thread at a time. Empty: there is no such picture.
using Icons = std::function<Picture(int icon)>;
Icons read_icons(std::shared_ptr<disc::Partition> disc, Larger larger = {});
// which picture of wicon.tpl the icon begins with, from wicon.bin; -1: none
int first_picture(const Bytes& list, int icon);

}  // namespace art
