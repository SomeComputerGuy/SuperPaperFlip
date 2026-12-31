#pragma once
#include <filesystem>

namespace desktop::places {

const std::filesystem::path& portable();
std::filesystem::path app_image();  // the AppImage this program runs from, or nothing
bool from_hidden_copy();

}  // namespace desktop::places
