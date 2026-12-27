// SPDX-License-Identifier: MPL-2.0
// Where the app's settings take the place of the game's page of controls, the word beside "-" at the screen's edge says so.
#pragma once
#include <cstddef>
#include <cstdint>

namespace console::own_words {

void start(bool on);  // with the disc's file table in memory
void loaded(uint64_t at, uint32_t size, uint32_t to);  // a part of the disc is in memory
// The word of one language in the text of its message file. It keeps its length.
void change(const char* language, char* text, size_t size);

}  // namespace console::own_words
