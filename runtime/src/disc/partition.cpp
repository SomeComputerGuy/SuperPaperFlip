// SPDX-License-Identifier: MPL-2.0
#include "partition.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>

namespace disc {
namespace {

constexpr uint32_t kMaxFile = 64 << 20;  // the largest file read whole (the game's largest is far smaller)

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

}  // namespace

bool Partition::lay_out(const std::vector<uint8_t>& boot, const std::vector<uint8_t>& table, uint32_t loader_size, uint32_t program_size, std::string& err) {
    if (boot.size() < 0x440 || table.size() < 12) return err = "the disc's file table is damaged", false;
    parts_ = {{0, {"/boot.bin", 0x440}}, {0x440, {"/bi2.bin", 0x2000}}, {0x2440, {"/apploader.img", loader_size}}};
    parts_[(uint64_t)be32(&boot[0x420]) << 2] = {"/main.dol", program_size};
    parts_[(uint64_t)be32(&boot[0x424]) << 2] = {"/fst.bin", (uint32_t)table.size()};
    // 12 bytes for each entry, the first one says how many there are, then the names
    const uint32_t count = be32(&table[8]);
    if (count > table.size() / 12) return err = "the disc's file table is damaged", false;
    struct Level { std::string path; uint32_t end; };
    std::vector<Level> levels{{"", count}};
    for (uint32_t i = 1; i < count; i++) {
        while (i >= levels.back().end && levels.size() > 1) levels.pop_back();
        const uint8_t* entry = &table[12 * i];
        const uint64_t name = 12ull * count + (be32(entry) & 0xFFFFFF);
        const uint8_t* end = name < table.size() ? (const uint8_t*)memchr(&table[name], 0, table.size() - name) : nullptr;
        if (!end) return err = "the disc's file table is damaged", false;
        const std::string own((const char*)&table[name], (const char*)end);
        if (own.empty() || own == "." || own == ".." || own.find_first_of("/\\:") != own.npos) return err = "the disc's file table is damaged", false;
        const std::string path = levels.back().path + own;
        if (entry[0]) levels.push_back({path + "/", be32(entry + 8)});
        else if (be32(entry + 8)) parts_[(uint64_t)be32(entry + 4) << 2] = {path, be32(entry + 8)};
    }
    return true;
}

namespace {
template <typename Read>
bool try_to(const Read& read, bool again) {
    if (read()) return true;
    for (const int pause : {50, 200, 500}) {
        if (!again) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(pause));
        if (read()) return true;
    }
    return false;
}
}  // namespace

bool Partition::read(uint64_t at, uint32_t size, uint8_t* to) {
    return try_to([&] { return read_now(at, size, to); }, tries_again);
}

bool Partition::read_part_now(uint64_t start, const Part& part, uint32_t from, uint32_t size, uint8_t* to) {
    std::shared_ptr<Partition> fresh;
    {
        const std::scoped_lock lock(choosing_);
        fresh = fresh_;
    }
    Partition& source = fresh ? *fresh : *this;
    const std::scoped_lock lock(source.reading_);
    return source.read_part(start, part, from, size, to);
}

bool Partition::read_now(uint64_t at, uint32_t size, uint8_t* to) {
    memset(to, 0, size);
    auto it = parts_.upper_bound(at);
    if (it != parts_.begin()) --it;
    for (; it != parts_.end() && it->first < at + size; ++it) {
        const uint64_t from = std::max(at, it->first), end = std::min(at + size, it->first + it->second.size);
        if (from < end && !read_part_now(it->first, it->second, (uint32_t)(from - it->first), (uint32_t)(end - from), to + (from - at))) return false;
        if (from == at && from < end) break;  // it reads this file, and past its end if at all
    }
    return true;
}

bool Partition::file(const std::string& name, std::vector<uint8_t>& out) {
    const auto it = std::ranges::find_if(parts_, [&](const auto& p) { return p.second.name == name; });
    if (it == parts_.end() || it->second.size > kMaxFile) return false;
    out.resize(it->second.size);
    return try_to([&] { return read_part_now(it->first, it->second, 0, it->second.size, out.data()); }, tries_again);
}

bool Partition::renew(std::unique_ptr<Partition> fresh) {
    if (fresh->parts_ != parts_) return false;
    const std::scoped_lock lock(choosing_);
    fresh_ = std::move(fresh);
    return true;
}

std::vector<std::string> Partition::names(const std::string& start, const std::string& end) const {
    std::vector<std::string> out;
    for (const auto& [at, part] : parts_)
        if (part.name.starts_with(start) && part.name.ends_with(end)) out.push_back(part.name);
    return out;
}

bool Partition::find(const std::string& name, uint64_t& start, uint32_t& size) const {
    for (const auto& [at, part] : parts_)
        if (part.name == name) return start = at, size = part.size, true;
    return false;
}

}  // namespace disc
