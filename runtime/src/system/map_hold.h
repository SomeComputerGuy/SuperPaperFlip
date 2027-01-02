// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "../input/remote.h"

namespace map_hold {

void set_on(bool on);
bool on();
void open();
void close();
bool is_open();
void game_menu();
bool holds();
void state_loaded();
input::Remote read(input::Remote remote);

bool wanted();
bool menu_wanted();
void forget();
void opened();
bool stays();
bool take_refused();

}  // namespace map_hold
