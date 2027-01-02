// SPDX-License-Identifier: MPL-2.0
#include <cstdio>
#include <filesystem>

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

class Folder final : public Partition {
public:
    bool open(const std::string& folder, std::string& err, std::string* incomplete) {
        folder_ = folder;
        std::vector<uint8_t> boot, table, loader, program;
        const std::string sys = folder + "/sys/";
        if (!read_whole(sys + "boot.bin", boot) || !read_whole(sys + "fst.bin", table)) return err = "the folder holds no unpacked Wii disc", false;
        const struct { const std::string path; std::vector<uint8_t>* to; } more[] = {
            {folder + "/tmd.bin", &metadata_}, {sys + "apploader.img", &loader}, {sys + "main.dol", &program}};
        const auto lacks = [&](const std::string& path) {
            if (incomplete) *incomplete = path.substr(folder.size() + 1);
            return err = path.substr(folder.size() + 1) + " is missing or too short", false;
        };
        for (const auto& m : more) if (!read_whole(m.path, *m.to)) return lacks(m.path);
        if (!lay_out(boot, table, (uint32_t)loader.size(), (uint32_t)program.size(), err)) return false;
        for (const auto& [start, part] : parts_) {
            std::error_code e;
            if (const uintmax_t size = std::filesystem::file_size(path_of(part), e); e || size < part.size) return lacks(path_of(part));
        }
        return true;
    }

private:
    std::string path_of(const Part& part) const { return folder_ + (part.name[0] == '/' ? "/sys" : "/files/") + part.name; }

    bool read_part(uint64_t, const Part& part, uint32_t from, uint32_t size, uint8_t* to) override {
        FILE* f = fopen(path_of(part).c_str(), "rb");
        const bool ok = f && fseek(f, (long)from, SEEK_SET) == 0 && fread(to, 1, size, f) == size;
        if (f) fclose(f);
        return ok;
    }

    std::string folder_;
};

}  // namespace

std::unique_ptr<Partition> open_folder(const std::string& folder, std::string& err, std::string* incomplete) {
    auto partition = std::make_unique<Folder>();
    if (!partition->open(folder, err, incomplete)) return nullptr;
    return partition;
}

}  // namespace disc
