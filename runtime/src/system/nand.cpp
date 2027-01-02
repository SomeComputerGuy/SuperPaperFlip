// SPDX-License-Identifier: MPL-2.0
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <functional>
#include <future>
#include <map>
#include <set>

#include "../gx/hash.h"
#include "../runtime.h"
#include "../platform.h"
#include "ios.h"
#include "save_file.h"
#include "saves.h"

namespace console::nand {
namespace {

std::map<std::string, std::vector<uint8_t>> g_files;
std::set<std::string> g_folders;
std::string g_saves, g_save_folder;  // the folder that is kept on the device, and where
std::atomic<uint32_t> g_not_kept{0};  // times that the device did not take a file of it
std::set<std::string> g_changed;     // files in it that were written to and not closed yet
std::map<std::string, std::vector<uint8_t>> g_files_before;  // what comes back when the device does not take the change
std::set<std::string> g_folders_before;
std::future<bool> g_device;  // the change is on its way
uint32_t g_changes = 0;
bool g_same_time = false;

std::string path_at(uint32_t address) { return {(const char*)ppc_ptr(address), strnlen((const char*)ppc_ptr(address), 64)}; }
bool exists(const std::string& path) { return g_files.count(path) || g_folders.count(path); }
std::string folder_of(const std::string& path) {
    const size_t cut = path.rfind('/');
    return cut == 0 || cut == std::string::npos ? "/" : path.substr(0, cut);
}
bool inside(const std::string& path, const std::string& folder) { return folder == "/" ? path != "/" : path.starts_with(folder + "/"); }

// The device gets a file of the save folder when it is complete: put there under its name, or closed after a change.
// The empty file that the game makes before it saves for the first time is not complete.
bool saved(const std::string& path) { return !g_saves.empty() && folder_of(path) == g_saves; }
std::string on_device(const std::string& path) { return path.substr(g_saves.size() + 1); }

// Slow storage can take a second: the game goes on meanwhile, and its request is answered afterwards (ios.cpp). Before the change to g_files.
void change_device(std::function<bool()> change) {
    settle();
    g_files_before = g_files, g_folders_before = g_folders;
    g_changes++;
    g_device = std::async(std::launch::async, [change = std::move(change)] {
        platform::set_thread_name("storage");
        return change();
    });
    if (g_same_time) g_device.wait();
}

int32_t rename(const std::string& from, const std::string& to) {
    if (!exists(from) || !g_folders.count(folder_of(to))) return kMissing;
    if (from == to) return 0;
    if (g_folders.count(to) || inside(to, from)) return kExists;
    if (!g_files.count(from)) {
        if (g_files.count(to)) return kExists;
        if (!g_saves.empty() && (from == g_saves || inside(g_saves, from))) return kInvalid;
        std::map<std::string, std::vector<uint8_t>> files;
        for (auto& [path, data] : g_files) files[inside(path, from) ? to + path.substr(from.size()) : path] = std::move(data);
        g_files = std::move(files);
        std::set<std::string> folders;
        for (const std::string& f : g_folders) folders.insert(f == from || inside(f, from) ? to + f.substr(from.size()) : f);
        g_folders = std::move(folders);
        return 0;
    }
    if (saved(to) || saved(from))
        change_device([where = g_save_folder, contents = g_files[from], new_name = saved(to) ? on_device(to) : "", old_name = saved(from) ? on_device(from) : ""] {
            if (!new_name.empty() && !saves::write(where, new_name, contents)) return false;
            if (!old_name.empty()) saves::remove(where, old_name);
            return true;
        });
    g_files[to] = std::move(g_files[from]);
    g_files.erase(from);
    return 0;
}

int32_t remove(const std::string& path) {
    if (!exists(path) || path == "/") return kMissing;
    std::vector<std::string> names;
    for (const auto& [file, data] : g_files)
        if (saved(file) && (file == path || inside(file, path))) names.push_back(on_device(file));
    if (!names.empty())
        change_device([where = g_save_folder, names] { return std::all_of(names.begin(), names.end(), [&](const std::string& name) { return saves::remove(where, name); }); });
    std::erase_if(g_files, [&](const auto& f) { return f.first == path || inside(f.first, path); });
    std::erase_if(g_folders, [&](const std::string& f) { return f == path || inside(f, path); });
    return 0;
}

}  // namespace

uint32_t changes() { return g_changes; }

bool on_its_way() { return g_device.valid() && g_device.wait_for(std::chrono::seconds(0)) != std::future_status::ready; }

void take_the_same_time() { g_same_time = true; }

bool settle() {
    if (!g_device.valid() || g_device.get()) return true;
    g_files = std::move(g_files_before), g_folders = std::move(g_folders_before);
    g_not_kept++;
    return false;
}

void clear() { settle(), g_files.clear(), g_folders = {"/"}, g_changed.clear(), g_saves.clear(), g_save_folder.clear(); }

bool keep_on_device(const std::string& folder, const std::string& where, std::string& err) {
    std::map<std::string, std::vector<uint8_t>> files;
    if (!saves::read(where, files, err, [](const std::string& name) { return save_file::is_one(name) || name == "banner.bin"; })) return false;
    add_folder(folder);
    for (auto& [name, contents] : files) {
        if (save_file::is_one(name) && save_file::look(contents).state == save_file::State::Damaged) {
            LOG("[saves] %s is damaged", name.c_str());
            contents = save_file::damaged();
        }
        g_files[folder + "/" + name] = std::move(contents);
    }
    g_saves = folder, g_save_folder = where;
    return true;
}

void changed(const std::string& path) { if (saved(path)) g_changed.insert(path); }

std::vector<uint8_t> save_files() {
    std::vector<uint8_t> out;
    const auto add = [&](const void* data, size_t size) {
        const uint32_t n = (uint32_t)size;
        out.insert(out.end(), (const uint8_t*)&n, (const uint8_t*)&n + 4);
        out.insert(out.end(), (const uint8_t*)data, (const uint8_t*)data + size);
    };
    for (const std::string& path : g_folders) add(path.data(), path.size());
    add("", 0);
    for (const auto& [path, data] : g_files)
        if (!saved(path)) add(path.data(), path.size()), add(data.data(), data.size());
    return out;
}

uint32_t not_kept() { return g_not_kept; }

uint64_t saves_key() {
    uint64_t key = 0;
    for (const auto& [path, data] : g_files)
        if (saved(path)) {
            const uint64_t all[] = {key, gx::hash64(path.data(), path.size()), gx::hash64(data.data(), data.size())};
            key = gx::hash64(all, sizeof all);
        }
    return key;
}

static bool read_files(const std::vector<uint8_t>& from, std::set<std::string>& folders, std::map<std::string, std::vector<uint8_t>>& files) {
    size_t at = 0;
    std::vector<uint8_t> next;
    const auto take = [&] {
        uint32_t n = 0;
        if (from.size() - at < 4) return false;
        memcpy(&n, &from[at], 4);
        if (from.size() - at - 4 < n) return false;
        next.assign(from.begin() + at + 4, from.begin() + at + 4 + n);
        at += 4 + n;
        return true;
    };
    for (;;) {
        if (!take()) return false;
        if (next.empty()) break;
        folders.insert({next.begin(), next.end()});
    }
    while (at < from.size()) {
        if (!take()) return false;
        std::string path(next.begin(), next.end());
        if (!take()) return false;
        files[std::move(path)] = std::move(next);
    }
    return true;
}

bool files_fit(const std::vector<uint8_t>& from) {
    std::set<std::string> folders;
    std::map<std::string, std::vector<uint8_t>> files;
    return read_files(from, folders, files);
}

void load_files(const std::vector<uint8_t>& from) {
    settle();
    std::set<std::string> folders;
    std::map<std::string, std::vector<uint8_t>> files;
    if (!read_files(from, folders, files)) return;
    for (auto& [path, data] : g_files) if (saved(path)) files[path] = std::move(data);
    g_files = std::move(files), g_folders = std::move(folders);
    if (!g_saves.empty()) add_folder(g_saves);
    g_changed.clear();
}

int32_t closed(const std::string& path) {
    settle();
    if (!g_changed.erase(path) || !g_files.count(path)) return 0;
    change_device([where = g_save_folder, name = on_device(path), contents = g_files[path]] { return saves::write(where, name, contents); });
    return 0;
}

void add_folder(const std::string& path) {
    if (path != "/") add_folder(folder_of(path));
    g_folders.insert(path);
}

void add(const std::string& path, std::vector<uint8_t> contents) {
    add_folder(folder_of(path));
    g_files[path] = std::move(contents);
}

std::vector<uint8_t>* find(const std::string& path) {
    const auto it = g_files.find(path);
    return it == g_files.end() ? nullptr : &it->second;
}

std::vector<std::string> names() {
    std::vector<std::string> all;
    for (const auto& [path, data] : g_files) all.push_back(path + " " + std::to_string(data.size()));
    return all;
}

int32_t control(uint32_t command, uint32_t in, uint32_t out, uint32_t out_size) {
    settle();
    switch (command) {
    case 3: case 9: {  // makes a folder, a file: owner and group come before the path
        const std::string path = path_at(in + 6);
        if (path.empty() || path[0] != '/') return kInvalid;
        if (exists(path)) return kExists;
        if (!g_folders.count(folder_of(path))) return kMissing;
        if (command == 3) g_folders.insert(path);
        else g_files[path];
        return 0;
    }
    case 5: return exists(path_at(in + 6)) ? 0 : kMissing;  // who may use it: the game alone uses it
    case 6: {
        const std::string path = path_at(in);
        if (!exists(path)) return kMissing;
        if (out_size < 0x4A) return kInvalid;
        memset(ppc_ptr(out), 0, out_size);
        memcpy(ppc_ptr(out + 6), path.data(), std::min<size_t>(path.size(), 63));
        for (uint32_t i = 0x46; i < 0x49; i++) st8(out + i, 3);  // owner, group and others may read and write
        return 0;
    }
    case 7: return remove(path_at(in));
    case 8: return rename(path_at(in), path_at(in + 64));
    default: fatal("the game asks its file system for %X, which is not known", command);
    }
}

int32_t control(uint32_t command, const std::vector<Vector>& in, const std::vector<Vector>& out) {
    if (in.empty() || out.empty()) return kInvalid;
    const std::string path = path_at(in[0].address);
    switch (command) {
    case 4: {  // the names in a folder, or only how many there are
        if (!g_folders.count(path)) return exists(path) ? kInvalid : kMissing;
        std::vector<std::string> names;
        for (const auto& [f, data] : g_files) if (f != path && folder_of(f) == path) names.push_back(f.substr(f.rfind('/') + 1));
        for (const std::string& f : g_folders) if (f != path && folder_of(f) == path) names.push_back(f.substr(f.rfind('/') + 1));
        uint32_t count = (uint32_t)names.size();
        if (in.size() >= 2 && out.size() >= 2) {
            count = std::min(count, ld32(in[1].address));
            uint32_t at = 0;
            for (uint32_t i = 0; i < count; i++) {
                if (at + names[i].size() + 1 > out[0].size) return kInvalid;
                memcpy(ppc_ptr(out[0].address + at), names[i].c_str(), names[i].size() + 1);
                at += (uint32_t)names[i].size() + 1;
            }
        }
        st32(out.back().address, count);
        return 0;
    }
    case 0xC: {  // how much of the console's memory a folder takes: blocks of 16 KB, files and folders
        if (out.size() < 2) return kInvalid;
        if (!g_folders.count(path)) return kMissing;
        uint32_t blocks = 0, entries = 1;
        for (const auto& [f, data] : g_files) if (inside(f, path)) blocks += (uint32_t)(data.size() + 0x3FFF) >> 14, entries++;
        for (const std::string& f : g_folders) entries += inside(f, path);
        st32(out[0].address, blocks);
        st32(out[1].address, entries);
        return 0;
    }
    default: fatal("the game asks its file system for %X, which is not known", command);
    }
}

}  // namespace console::nand
