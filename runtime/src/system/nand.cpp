// SPDX-License-Identifier: MPL-2.0
#include <algorithm>
#include <cstring>
#include <map>
#include <set>

#include "../runtime.h"
#include "ios.h"

namespace console::nand {
namespace {

std::map<std::string, std::vector<uint8_t>> g_files;
std::set<std::string> g_folders;

std::string path_at(uint32_t address) { return {(const char*)ppc_ptr(address), strnlen((const char*)ppc_ptr(address), 64)}; }
bool exists(const std::string& path) { return g_files.count(path) || g_folders.count(path); }
std::string folder_of(const std::string& path) {
    const size_t cut = path.rfind('/');
    return cut == 0 || cut == std::string::npos ? "/" : path.substr(0, cut);
}
bool inside(const std::string& path, const std::string& folder) { return folder == "/" ? path != "/" : path.starts_with(folder + "/"); }

}  // namespace

void clear() { g_files.clear(), g_folders = {"/"}; }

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
    case 7: {
        const std::string path = path_at(in);
        if (!exists(path) || path == "/") return kMissing;
        std::erase_if(g_files, [&](const auto& f) { return f.first == path || inside(f.first, path); });
        std::erase_if(g_folders, [&](const std::string& f) { return f == path || inside(f, path); });
        return 0;
    }
    case 8: {
        const std::string from = path_at(in), to = path_at(in + 64);
        if (!exists(from) || !g_folders.count(folder_of(to))) return kMissing;
        if (!g_files.count(from)) fatal("the game renames the folder %s; that is not supported yet", from.c_str());
        if (g_folders.count(to)) return kExists;
        if (from != to) g_files[to] = std::move(g_files[from]), g_files.erase(from);
        return 0;
    }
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
