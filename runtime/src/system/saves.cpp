// SPDX-License-Identifier: MPL-2.0
#include "saves.h"

#include <fcntl.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>

#include "../runtime.h"
#include "save_file.h"

namespace fs = std::filesystem;

namespace console::saves {
namespace {

constexpr const char *kNew = ".new", *kFolder = "/backups/", *kStays = ".kept";
constexpr int kMuchPlay = 60;  // minutes
std::mutex g_one;  // at a time: all calls use the same names for unfinished files

enum class There { No, Yes, Unknown };
There there(const std::string& path) {
    std::error_code e;
    const bool yes = fs::exists(path, e);
    return e ? There::Unknown : yes ? There::Yes : There::No;
}

// the numbers of the backups of a file, in order: those that go in time, or those that stay
std::vector<uint32_t> backups(const std::string& folder, const std::string& name, bool stay) {
    std::vector<uint32_t> numbers;
    std::error_code e;
    for (fs::directory_iterator it(folder + kFolder, e), end; !e && it != end; it.increment(e)) {
        const std::string file = it->path().filename().string();
        if (!file.starts_with(name + ".")) continue;
        std::string number = file.substr(name.size() + 1);
        if (number.ends_with(kStays) != stay) continue;
        if (stay) number.resize(number.size() - strlen(kStays));
        if (!number.empty() && number.size() < 10 && std::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; })) numbers.push_back((uint32_t)atoi(number.c_str()));
    }
    std::sort(numbers.begin(), numbers.end());
    return numbers;
}

// A new game over a long one, or an old one brought back: ten more saves and the long one would be gone.
bool loses_play(const std::vector<uint8_t>& now, const std::vector<uint8_t>& next) {
    const save_file::Look a = save_file::look(now), b = save_file::look(next);
    return a.state == save_file::State::Used && a.minutes > kMuchPlay + (b.state == save_file::State::Used ? b.minutes : 0);
}

// Keeps the file as it is now, before `next` takes its place. True also when there is nothing to keep.
bool back_up(const std::string& folder, const std::string& name, const std::vector<uint8_t>& next) {
    std::vector<uint8_t> now, last;
    std::error_code e;
    if (const There now = there(folder + "/" + name); now != There::Yes) return now == There::No;
    if (!read_file(folder + "/" + name, now)) return false;
    std::vector<uint32_t> old = backups(folder, name, false);
    const std::vector<uint32_t> stay = backups(folder, name, true);
    const std::string base = folder + kFolder + name + ".";
    // the last one is the same when the write after it did not end
    if (old.empty() || !read_file(base + std::to_string(old.back()), last) || last != now) {
        if (fs::create_directories(folder + kFolder, e) && !write_folder(folder)) return false;
        old.push_back(std::max(old.empty() ? 0 : old.back(), stay.empty() ? 0 : stay.back()) + 1);
        const std::string copy = base + std::to_string(old.back());
        if (!write_file(copy, now)) return false;
        if (const auto time = fs::last_write_time(folder + "/" + name, e); !e) fs::last_write_time(copy, time, e);  // when the player saved
    }
    if (loses_play(now, next)) {
        const std::string last_one = base + std::to_string(old.back());
        if (rename_for_good(last_one, last_one + kStays)) old.pop_back();
        else LOG("[saves] %s goes in time", last_one.c_str());
    }
    for (size_t i = 0; i + kBackups < old.size(); i++) unlink((base + std::to_string(old[i])).c_str());
    return true;
}

// of writes that did not end
void remove_parts(const std::string& folder) {
    std::error_code e;
    std::vector<fs::path> parts;
    for (fs::directory_iterator it(folder, e), end; !e && it != end; it.increment(e))
        if (it->path().filename().string().ends_with(kNew)) parts.push_back(it->path());
    for (const fs::path& part : parts) fs::remove(part, e);
}

}  // namespace

bool rename_over(const std::string& from, const std::string& to) {
#ifdef _WIN32
    // elsewhere a "read-only" file can be replaced too
    if (const DWORD now = GetFileAttributesW(fs::path(to).c_str()); now != INVALID_FILE_ATTRIBUTES && (now & FILE_ATTRIBUTE_READONLY)) SetFileAttributesW(fs::path(to).c_str(), now & ~FILE_ATTRIBUTE_READONLY);
    // a virus scanner or an indexer may hold a new file for a moment
    for (int tries = 0;; ++tries) {
        if (MoveFileExW(fs::path(from).c_str(), fs::path(to).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        const DWORD error = GetLastError();
        if (tries == 20 || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION)) return false;
        Sleep(25);
    }
#else
    return rename(from.c_str(), to.c_str()) == 0;
#endif
}

bool read_file(const std::string& path, std::vector<uint8_t>& to) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    to.clear();
    uint8_t part[16384];
    for (size_t n; (n = fread(part, 1, sizeof part, f)) > 0;) to.insert(to.end(), part, part + n);
    const bool ok = !ferror(f);
    fclose(f);
    return ok;
}

bool on_device(int file) {
#ifdef _WIN32
    return _commit(file) == 0;
#else
    // another app's document or a network drive may not know this step
    return fsync(file) == 0 || errno == EINVAL || errno == ENOSYS || errno == EROFS;
#endif
}

// The new name of a file lasts only when its folder is written, too. Windows has no such step; some storage of
// Android devices cannot do it, which is no failure.
bool write_folder([[maybe_unused]] const std::string& folder) {
#ifndef _WIN32
    const int fd = open(folder.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return errno != EIO;
    int rc;
    while ((rc = fsync(fd)) != 0 && errno == EINTR) {}
    const bool ok = rc == 0 || (errno != EIO && errno != ENOSPC && errno != EDQUOT);
    close(fd);
    return ok;
#else
    return true;
#endif
}

// FAT writes a new name first and where its contents are only with the file or folder itself, so both are flushed.
bool rename_for_good(const std::string& from, const std::string& to) {
    const fs::path folder = fs::path(to).parent_path();
    return rename_over(from, to) && write_folder(to) && write_folder(folder.empty() ? "." : folder.string());
}

bool write_file(const std::string& path, const std::vector<uint8_t>& contents) {
    const std::string part = path + kNew;
    FILE* f = fopen(part.c_str(), "wb");
    return put_in_place(f, f && fwrite(contents.data(), 1, contents.size(), f) == contents.size(), part, path);
}

bool put_in_place(FILE* f, bool written, const std::string& part, const std::string& path) {
    bool ok = f && written && fflush(f) == 0 && on_device(fileno(f));
    if (f) ok &= fclose(f) == 0;
    if (ok && rename_for_good(part, path)) return true;
    unlink(part.c_str());
    return false;
}

bool read(const std::string& folder, std::map<std::string, std::vector<uint8_t>>& files, std::string& err) {
    const std::lock_guard lock(g_one);
    std::error_code e;
    fs::create_directories(folder, e);
    remove_parts(folder), remove_parts(folder + kFolder);
    fs::directory_iterator it(folder, e);
    if (e) return err = "cannot use the folder for save files " + folder, false;
    for (const fs::directory_iterator end; !e && it != end; it.increment(e)) {
        const std::string name = it->path().filename().string();
        const bool file = it->is_regular_file(e);
        if (e) break;
        if (!file) continue;
        if (!read_file(folder + "/" + name, files[name])) return err = "cannot read the save file " + folder + "/" + name, false;
    }
    return e ? (err = "cannot read the folder for save files " + folder, false) : true;
}

bool write(const std::string& folder, const std::string& name, const std::vector<uint8_t>& contents) {
    const std::lock_guard lock(g_one);
    if (back_up(folder, name, contents) && write_file(folder + "/" + name, contents)) return true;
    LOG("[saves] %s could not be written to %s", name.c_str(), folder.c_str());
    return false;
}

bool remove(const std::string& folder, const std::string& name) {
    const std::lock_guard lock(g_one);
    const There now = there(folder + "/" + name);
    if (now == There::No) return true;
    if (now == There::Unknown || !back_up(folder, name, {}) || unlink((folder + "/" + name).c_str()) != 0 || !write_folder(folder))
        return LOG("[saves] %s could not be deleted", name.c_str()), false;
    return true;
}

}  // namespace console::saves
