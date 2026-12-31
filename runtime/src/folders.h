#pragma once
#include <filesystem>
#include <string>

namespace folders {

bool writable(const std::filesystem::path& folder);
bool write_whole(const std::filesystem::path& file, const std::string& text);
void sync(const std::filesystem::path& path);

}  // namespace folders
