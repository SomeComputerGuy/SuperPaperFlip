// SPDX-License-Identifier: MPL-2.0
// The items of the running game by the names that the game itself has for them.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace item_names {

// The text `key` of the game's common messages, in UTF-8 and without the marks for the game's own letters; empty if there is none.
// `messages`: where the game keeps its message files.
std::string message(uint32_t messages, std::string_view key);
// `entry`: the item's place in the game's list of all items
std::string name(uint32_t messages, uint32_t entry);

// `text` of a message file without its marks, in UTF-8; `japanese`: as it is there, in Shift JIS
std::string plain(std::string_view text, bool japanese = false);

// Japanese as the discs have it (Shift JIS), as far as the items' names use it
std::string from_japanese(std::string_view text);

}  // namespace item_names
