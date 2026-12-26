#pragma once
#include <filesystem>

namespace desktop::places {

const std::filesystem::path& portable();
bool from_hidden_copy();

}  // namespace desktop::places
