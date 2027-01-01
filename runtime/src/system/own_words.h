// SPDX-License-Identifier: MPL-2.0
// "+" opens the app's options, and "-" the game's menu, as "+" on a Wii; the game's page of controls is left out. So the game shows the
// two pictures the other way round, also on the strips at the screen's edges, and the word at the screen's edge that told of the page says what is there now.
#pragma once
#include <cstddef>
#include <cstdint>

namespace console::own_words {

void start(bool on);  // with the disc's file table in memory
void loaded(uint64_t at, uint32_t size, uint32_t to);  // a part of the disc is in memory
void state_loaded();  // all memory is that of a save state, which may be older than this
// A file of messages. It keeps its length.
void change_text(char* text, size_t size);
// wicon.bin: how many pictures there are, then where each is described. false: it is another file.
bool change_pictures(uint8_t* file, size_t size);

}  // namespace console::own_words
