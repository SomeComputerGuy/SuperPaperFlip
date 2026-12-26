// SPDX-License-Identifier: MPL-2.0
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

#include "partition.h"

namespace disc {
namespace {

bool read_whole(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    uint8_t part[65536];
    for (size_t n; (n = fread(part, 1, sizeof part, f)) > 0;) out.insert(out.end(), part, part + n);
    const bool ok = !ferror(f);
    fclose(f);
    return ok;
}

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

class Folder final : public Partition {
public:
    bool open(const std::string& folder, std::string& err) {
        std::vector<uint8_t> boot, table, part;
        const std::string sys = folder + "/sys/";
        if (!read_whole(sys + "boot.bin", boot) || boot.size() < 0x440 || !read_whole(sys + "fst.bin", table) || table.size() < 12)
            return err = folder + " holds no unpacked Wii disc", false;
        if (!read_whole(folder + "/tmd.bin", metadata_)) return err = "cannot read " + folder + "/tmd.bin", false;
        const struct { uint64_t at; const char* name; } parts[] = {
            {0, "boot.bin"}, {0x440, "bi2.bin"}, {0x2440, "apploader.img"},
            {(uint64_t)be32(&boot[0x420]) << 2, "main.dol"}, {(uint64_t)be32(&boot[0x424]) << 2, "fst.bin"}};
        for (const auto& p : parts) {
            if (!read_whole(sys + p.name, part)) return err = "cannot read " + sys + p.name, false;
            files_[p.at] = {(uint32_t)part.size(), sys + p.name};
        }
        // the file table: 12 bytes for each entry, the first one says how many there are, then the names
        const uint32_t count = be32(&table[8]);
        if (count > table.size() / 12) return err = "the file table of " + folder + " is damaged", false;
        struct Level { std::string path; uint32_t end; };
        std::vector<Level> levels{{folder + "/files", count}};
        for (uint32_t i = 1; i < count; i++) {
            while (i >= levels.back().end && levels.size() > 1) levels.pop_back();
            const uint8_t* entry = &table[12 * i];
            const uint64_t name = 12ull * count + (be32(entry) & 0xFFFFFF);
            const uint8_t* end = name < table.size() ? (const uint8_t*)memchr(&table[name], 0, table.size() - name) : nullptr;
            if (!end) return err = "the file table of " + folder + " is damaged", false;
            const std::string path = levels.back().path + "/" + std::string((const char*)&table[name], (const char*)end);
            if (entry[0]) levels.push_back({path, be32(entry + 8)});
            else if (be32(entry + 8)) files_[(uint64_t)be32(entry + 4) << 2] = {be32(entry + 8), path};
        }
        return true;
    }

    bool read(uint64_t at, uint32_t size, uint8_t* to) override {
        memset(to, 0, size);
        auto it = files_.upper_bound(at);
        if (it != files_.begin()) --it;
        for (; it != files_.end() && it->first < at + size; ++it) {
            const uint64_t from = std::max(at, it->first), end = std::min(at + size, it->first + it->second.size);
            if (from >= end) continue;
            FILE* f = fopen(it->second.path.c_str(), "rb");
            const bool ok = f && fseek(f, (long)(from - it->first), SEEK_SET) == 0 && fread(to + (from - at), 1, end - from, f) == end - from;
            if (f) fclose(f);
            if (!ok) return false;
        }
        return true;
    }

private:
    struct File {
        uint32_t size;
        std::string path;
    };
    std::map<uint64_t, File> files_;  // by where they start on the disc
};

}  // namespace

std::unique_ptr<Partition> open_folder(const std::string& folder, std::string& err) {
    auto partition = std::make_unique<Folder>();
    if (!partition->open(folder, err)) return nullptr;
    return partition;
}

}  // namespace disc
