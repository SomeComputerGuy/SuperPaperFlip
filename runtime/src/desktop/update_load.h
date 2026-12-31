#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

#include "../update.h"

namespace desktop::update_load {

// what the files of this system are called in a release, before the version
#if defined(__aarch64__)
#define SUPERPAPERFLIP_CPU "aarch64"
#else
#define SUPERPAPERFLIP_CPU "x86_64"
#endif
#if defined(_WIN32)
inline constexpr const char* kName = "superpaperflip-windows-" SUPERPAPERFLIP_CPU;
#elif defined(__APPLE__)
#if defined(__aarch64__)
inline constexpr const char* kName = "superpaperflip-macos-arm64";
#else
inline constexpr const char* kName = "superpaperflip-macos-x86_64";
#endif
#else
inline constexpr const char* kName = "superpaperflip-linux-" SUPERPAPERFLIP_CPU;
#endif
#undef SUPERPAPERFLIP_CPU

struct Check {
    update::Found seen = update::Found::Unreadable;
    int64_t again = 0;
    update::Release release;
};
Check check(const std::string& own, const update::Package& package, bool pre, int64_t not_before, const std::atomic<bool>& stop);

enum class Result { Done, Lost, Damaged, NotWritten };
bool holds(const std::filesystem::path& file, const update::Release& release);
Result load(const update::Release& release, const std::filesystem::path& to, std::atomic<uint64_t>& done, const std::atomic<bool>& stop);

}  // namespace desktop::update_load
