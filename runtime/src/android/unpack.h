#pragma once
#include <functional>
#include <string>

constexpr const char* kNotAnArchive = "not an archive this app can read";
// "" when done, else why not. One packed file that is no archive (gzip, bzip2, xz, zstd) counts as one.
std::string unpack(int fd, const std::string& dest, const std::function<bool()>& stopped = nullptr);
