// SPDX-License-Identifier: MPL-2.0
#include "saves.h"

#include <fcntl.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "../runtime.h"

namespace fs = std::filesystem;

namespace console::saves {
namespace {

constexpr const char *kNew = ".new", *kFolder = "/backups/";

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

// until the device has it, not only the system
bool finish(FILE* f) {
#ifdef _WIN32
    return fflush(f) == 0 && _commit(_fileno(f)) == 0;
#else
    return fflush(f) == 0 && fsync(fileno(f)) == 0;
#endif
}

// The new name of a file lasts only when its folder is written, too. Windows has no such step.
void write_folder([[maybe_unused]] const std::string& folder) {
#ifndef _WIN32
    const int fd = open(folder.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    fsync(fd);
    close(fd);
#endif
}

// under another name first, then in one step in place of the old file
bool replace(const std::string& folder, const std::string& name, const std::vector<uint8_t>& contents) {
    const std::string path = folder + name, part = path + kNew;
    FILE* f = fopen(part.c_str(), "wb");
    bool ok = f && fwrite(contents.data(), 1, contents.size(), f) == contents.size() && finish(f);
    if (f) ok &= fclose(f) == 0;
    std::error_code e;
    if (ok) fs::rename(part, path, e);
    if (ok && !e) return write_folder(folder), true;
    unlink(part.c_str());
    return false;
}

// the numbers of the backups of a file, in order
std::vector<uint32_t> backups(const std::string& folder, const std::string& name) {
    std::vector<uint32_t> numbers;
    std::error_code e;
    for (fs::directory_iterator it(folder + kFolder, e), end; !e && it != end; it.increment(e)) {
        const std::string file = it->path().filename().string();
        if (!file.starts_with(name + ".")) continue;
        const std::string number = file.substr(name.size() + 1);
        if (!number.empty() && number.size() < 10 && std::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; })) numbers.push_back((uint32_t)atoi(number.c_str()));
    }
    std::sort(numbers.begin(), numbers.end());
    return numbers;
}

// Keeps the file as it is now. True also when there is nothing to keep.
bool back_up(const std::string& folder, const std::string& name) {
    std::vector<uint8_t> now, last;
    std::error_code e;
    if (!fs::exists(folder + "/" + name, e)) return true;
    if (!read_file(folder + "/" + name, now)) return false;
    std::vector<uint32_t> old = backups(folder, name);
    const std::string base = folder + kFolder + name + ".";
    // the last one is the same when the write after it did not end
    if (old.empty() || !read_file(base + std::to_string(old.back()), last) || last != now) {
        fs::create_directories(folder + kFolder, e);
        old.push_back(old.empty() ? 1 : old.back() + 1);
        if (!replace(folder + kFolder, name + "." + std::to_string(old.back()), now)) return false;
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

bool read(const std::string& folder, std::map<std::string, std::vector<uint8_t>>& files, std::string& err) {
    std::error_code e;
    fs::create_directories(folder, e);
    remove_parts(folder), remove_parts(folder + kFolder);
    fs::directory_iterator it(folder, e);
    if (e) return err = "cannot use the folder for save files " + folder, false;
    for (const fs::directory_iterator end; !e && it != end; it.increment(e)) {
        const std::string name = it->path().filename().string();
        if (!it->is_regular_file(e)) continue;
        if (!read_file(folder + "/" + name, files[name])) return err = "cannot read the save file " + folder + "/" + name, false;
    }
    return e ? (err = "cannot read the folder for save files " + folder, false) : true;
}

bool write(const std::string& folder, const std::string& name, const std::vector<uint8_t>& contents) {
    if (back_up(folder, name) && replace(folder + "/", name, contents)) return true;
    LOG("[saves] %s could not be written to %s", name.c_str(), folder.c_str());
    return false;
}

bool remove(const std::string& folder, const std::string& name) {
    std::error_code e;
    if (!fs::exists(folder + "/" + name, e)) return true;
    if (!back_up(folder, name) || unlink((folder + "/" + name).c_str()) != 0) return LOG("[saves] %s could not be deleted", name.c_str()), false;
    write_folder(folder);
    return true;
}

}  // namespace console::saves
