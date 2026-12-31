#pragma once
#include <filesystem>

namespace desktop::places {

bool by_launcher();  // RecompLauncher started this program and brings its new versions
const std::filesystem::path& portable();
std::filesystem::path app_image();  // the AppImage this program runs from, or nothing
bool from_hidden_copy();

}  // namespace desktop::places
