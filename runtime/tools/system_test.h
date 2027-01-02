// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstdint>
#include <string>

#include "ppc.h"

void check(bool ok, const std::string& what);
Cpu new_console(uint32_t field_ticks = 1000000);  // without a game: `Cpu` stands for the code that runs

void input_tests();                             // system_input_test.cpp
void sound_tests();                             // system_sound_test.cpp
void save_tests(const std::string& new_folder);  // system_save_test.cpp
void untrusted_tests(const std::string& folder);  // untrusted_test.cpp
void crash_redact_tests();                      // crash_redact_test.cpp
void mods_tests();                              // system_mods_test.cpp
void hud_tests();                               // hud_test.cpp
void hud_map_tests();                           // hud_map_test.cpp
void hud_page_tests();                          // hud_page_test.cpp
void hud_rooms_tests();                         // hud_rooms_test.cpp
void hud_chapter_tests();                       // hud_chapter_test.cpp
void hud_level_map_tests();
