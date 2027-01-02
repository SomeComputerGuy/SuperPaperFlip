// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <SDL3/SDL.h>

#include <memory>

#include "../art/picture.h"
#include "../disc/partition.h"

namespace desktop::map_view {

void prepare(std::shared_ptr<disc::Partition> disc, art::Larger larger);
void press();
void open();
void choose();
bool event(const SDL_Event& e);
void tick();
int patience(int otherwise);
void close();

}  // namespace desktop::map_view
