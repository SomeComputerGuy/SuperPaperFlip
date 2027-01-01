#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

constexpr const char* kNotAnArchive = "not an archive this app can read";
// "" when done, else why not. One packed file that is no archive (gzip, bzip2, xz, zstd) counts as one.
std::string unpack(int fd, const std::string& dest, const std::function<bool()>& stopped = nullptr);
// How far the one that is being unpacked is: bytes read of the archive, and its size; 0, 0: none is. For any thread.
struct Unpacking {
    std::atomic<uint64_t> read{0}, size{0};
};
extern Unpacking g_unpacking;
