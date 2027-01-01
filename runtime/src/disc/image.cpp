#include "image.h"

#include <nod.h>

#include <algorithm>
#include <filesystem>

#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../android/unpack.h"
#include "../runtime.h"
#include "crypto.h"

extern "C" bool nod_guard(void (*run)(void*), void* data);  // cmake/patch_nod.cmake

namespace fs = std::filesystem;

namespace disc {
namespace {

std::shared_ptr<NodHandle> own(NodHandle* h) { return h ? std::shared_ptr<NodHandle>(h, nod_free) : nullptr; }

constexpr int64_t kMaxFile = 64 << 20;  // the largest file read whole (the game's largest is far smaller)

std::string nod_error() {
    const char* e = nod_error_message();
    return e && *e ? e : "unknown error";
}

// runs f, which calls nod; false when a damaged image made nod give up
template <typename F>
bool guarded(F f, std::string& err) {
    if (nod_guard([](void* data) { (*(F*)data)(); }, &f)) return true;
    err = "the disc image is damaged";
    return false;
}

std::string nfs_in(const std::string& folder) {
    for (const char* name : {"/content/hif_000000.nfs", "/hif_000000.nfs"}) {
        std::error_code e;
        if (fs::is_regular_file(folder + name, e)) return folder + name;
    }
    return "";
}

constexpr const char* kOpenFile = "fd:";
#ifdef _WIN32
int open_file(const std::string&) { return -1; }
NodResult open_disc(const std::string& path, const NodDiscOptions& options, NodHandle** disc) { return nod_disc_open(path.c_str(), &options, disc); }
#else
int open_file(const std::string& path) { return path.starts_with(kOpenFile) ? atoi(path.c_str() + strlen(kOpenFile)) : -1; }

NodResult open_disc(const std::string& path, const NodDiscOptions& options, NodHandle** disc) {
    const int fd = open_file(path);
    if (fd < 0) return nod_disc_open(path.c_str(), &options, disc);
    // closed by nod; the caller keeps its own
    const NodDiscStream stream{(void*)(intptr_t)dup(fd),
        [](void* data, uint64_t offset, void* out, size_t size) -> int64_t { return pread((int)(intptr_t)data, out, size, (off_t)offset); },
        [](void* data) -> int64_t { struct stat s; return fstat((int)(intptr_t)data, &s) ? -1 : (int64_t)s.st_size; },
        [](void* data) { ::close((int)(intptr_t)data); }};
    return nod_disc_open_stream(&stream, &options, disc);
}
#endif

}  // namespace

std::unique_ptr<Image> Image::open(const std::string& path, std::string& err) {
    std::string file = path;
    std::error_code e;
    if (fs::is_directory(path, e)) {
        file = nfs_in(path);
        if (file.empty()) return err = "no disc image in this folder", nullptr;
    }
    const NodDiscOptions options{NOD_PARTITION_ENCRYPTION_ORIGINAL, 0};
    NodHandle *disc = nullptr, *game = nullptr;
    NodDiscHeader header;
    NodResult result = NOD_RESULT_ERR_OTHER;
    const bool whole = guarded([&] {
        result = open_disc(file, options, &disc);
        if (result == NOD_RESULT_OK) result = nod_disc_header(disc, &header);
        if (result == NOD_RESULT_OK) result = nod_disc_open_partition_kind(disc, NOD_PARTITION_KIND_DATA, nullptr, &game);
    }, err);
    auto image = std::unique_ptr<Image>(new Image);
    image->game_ = own(game);
    if (whole && result != NOD_RESULT_OK) err = nod_error();
    const Handle closed = own(disc);
    if (!whole || result != NOD_RESULT_OK) return nullptr;
    if (!nod_partition_is_wii(game)) return err = "not a Wii disc", nullptr;
    image->gameId_.assign(header.game_id, sizeof header.game_id);
    return image;
}

bool Image::main_program(std::vector<uint8_t>& out, std::string& err) const {
    NodPartitionMeta meta;
    if (nod_partition_meta(game_.get(), &meta) != NOD_RESULT_OK) return err = nod_error(), false;
    out.assign(meta.raw_dol.data, meta.raw_dol.data + meta.raw_dol.size);
    return true;
}

bool Image::file(const std::string& name, std::vector<uint8_t>& out, std::string& err) const {
    NodNodeKind kind = NOD_NODE_KIND_DIRECTORY;
    uint32_t size = 0, index = NOD_FST_STOP;
    if (!guarded([&] { index = nod_partition_find_file(game_.get(), name.c_str(), &kind, &size); }, err)) return false;
    if (index == NOD_FST_STOP || kind != NOD_NODE_KIND_FILE || size > kMaxFile) return err = "the disc has no file " + name, false;
    out.resize(size);
    Handle f;  // closed after a panic as well
    size_t at = 0;
    int64_t n = -1;
    if (!guarded([&] {
        NodHandle* opened = nullptr;
        if (nod_partition_open_file(game_.get(), index, &opened) != NOD_RESULT_OK) return;
        f = own(opened);
        n = 1;
        while (at < size && n > 0) {
            n = nod_read(f.get(), out.data() + at, size - at);
            if (n > 0) at += (size_t)n;
        }
    }, err)) return false;
    if (f && at == size) return true;
    err = name + ": " + (n < 0 ? nod_error() : "the disc image ends too early");
    return false;
}

namespace {

class ImagePartition final : public Partition {
public:
    ImagePartition(std::shared_ptr<NodHandle> game) : game_(std::move(game)) {}
    bool open(std::string& err) {
        NodPartitionMeta m;
        if (nod_partition_meta(game_.get(), &m) != NOD_RESULT_OK) return err = nod_error(), false;
        const auto bytes = [](const NodBlob& b) { return std::vector<uint8_t>(b.data, b.data + b.size); };
        metadata_ = bytes(m.raw_tmd);
        return lay_out(bytes(m.raw_boot), bytes(m.raw_fst), (uint32_t)m.raw_apploader.size, (uint32_t)m.raw_dol.size, err);
    }

private:
    bool read_part(uint64_t start, const Part&, uint32_t from, uint32_t size, uint8_t* to) override {
        std::string err;
        uint32_t done = 0;
        return guarded([&] {
            if (nod_seek(game_.get(), (int64_t)(start + from), 0) < 0) return;
            for (int64_t n = 1; done < size && n > 0;) if ((n = nod_read(game_.get(), to + done, size - done)) > 0) done += (uint32_t)n;
        }, err) && done == size;
    }

    std::shared_ptr<NodHandle> game_;
};


// the largest first: the image, before notes and pictures beside it
std::vector<std::pair<uint64_t, std::string>> files_in(const std::string& folder) {
    std::vector<std::pair<uint64_t, std::string>> files;
    std::error_code e;
    for (fs::recursive_directory_iterator it(folder, e), end; !e && it != end; it.increment(e))
        if (it->is_regular_file(e)) files.push_back({it->file_size(e), it->path().generic_string()});
    std::sort(files.rbegin(), files.rend());
    return files;
}

// Tells archives apart: the size and samples from start to end, where archives have their lists and checksums. "": not possible.
std::string mark_of(int fd) {
    constexpr uint64_t kSamples = 64, kSample = 4096;
    struct stat s;
    if (fstat(fd, &s) != 0 || s.st_size <= 0) return "";
    const uint64_t size = (uint64_t)s.st_size, last = size > kSample ? size - kSample : 0;
    std::vector<uint8_t> samples(kSamples * kSample);
    for (uint64_t i = 0; i < kSamples; i++)
        if (pread(fd, samples.data() + i * kSample, kSample, (off_t)(last * i / (kSamples - 1))) <= 0) return "";
    uint8_t sum[20];
    sha1(samples.data(), samples.size(), sum);
    std::string mark = std::to_string(size) + "-";
    for (uint8_t x : sum) mark += "0123456789abcdef"[x >> 4], mark += "0123456789abcdef"[x & 15];
    return mark;
}

// The folder of an unpacked archive is named after the archive and the size of all that is in it, so one that has lost
// files since (Android may empty the cache folder) is not taken for a whole one.
std::string kept_name(const std::string& mark, const std::string& folder) {
    uint64_t all = 0;
    for (const auto& [size, name] : files_in(folder)) all += size;
    return mark + "-" + std::to_string(all);
}

std::unique_ptr<Image> open_kept(const std::string& mark, const std::string& work, std::string& path) {
    std::error_code e;
    for (fs::directory_iterator it(work, e), end; !e && it != end; it.increment(e)) {
        const std::string folder = it->path().generic_string();
        if (it->path().filename().string() != kept_name(mark, folder)) continue;
        for (const auto& [size, name] : files_in(folder)) {
            std::string reason;
            if (auto image = Image::open(name, reason)) return path = name, std::move(image);
        }
    }
    return nullptr;
}

// Unpacks archives in archives until there is an image; `folder` is where it is then.
bool unpack_image(int fd, const std::string& work, int depth, std::string& folder, std::string& err, const std::function<bool()>& stopped) {
    std::error_code e;
    folder = work + "/" + std::to_string(depth);
    fs::remove_all(folder, e);
    fs::create_directories(folder, e);
    const std::string why = unpack(fd, folder, stopped);
    if (why == kNotAnArchive) return false;  // and `err` says what is wrong with it as an image
    if (!why.empty()) return err = why, false;
    err = "no disc image in this archive";
    for (const auto& [size, name] : files_in(folder)) {
        std::string inner, reason;
        if (Image::open(name, reason)) return true;
        const int packed = depth < 2 ? ::open(name.c_str(), O_RDONLY | O_CLOEXEC) : -1;
        if (packed < 0) continue;
        const bool found = unpack_image(packed, work, depth + 1, inner, reason, stopped);
        ::close(packed);
        if (found) return folder = inner, true;
        if (stopped && stopped()) return err = reason, false;
    }
    return false;
}

}  // namespace

namespace {

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

// The whole disc with its game partition decrypted, by sectors: each has 1 KB of checksums in front of 31 KB of data.
// Only sectors with files count: images often leave the others out.
class Sectors {
public:
    static constexpr uint32_t kSector = 0x8000, kSums = 0x400, kData = kSector - kSums;

    bool open(const std::string& path) {
        const NodDiscOptions options{NOD_PARTITION_ENCRYPTION_FORCE_DECRYPTED, 0};
        NodHandle *disc = nullptr, *game = nullptr;
        std::string file = path, err;
        std::error_code e;
        if (fs::is_directory(path, e)) file = nfs_in(path);
        guarded([&] {
            if (open_disc(file, options, &disc) == NOD_RESULT_OK) nod_disc_open_partition_kind(disc, NOD_PARTITION_KIND_DATA, nullptr, &game);
        }, err);
        disc_ = own(disc), game_ = own(game);
        NodPartitionMeta meta;
        if (!game_ || nod_partition_meta(game, &meta) != NOD_RESULT_OK || !meta.raw_h3_table.data) return false;
        table_.assign(meta.raw_h3_table.data, meta.raw_h3_table.data + meta.raw_h3_table.size);
        uint8_t b[0x40];
        if (!read(0x60, b, 1) || b[0]) return false;  // without checksums
        if (!read(0x40000, b, 0x20)) return false;
        for (int group = 0; group < 4; group++) {
            const uint32_t count = std::min(be32(b + 8 * group), 32u);
            for (uint32_t i = 0; i < count; i++) {
                uint8_t entry[8], at[4];
                if (!read(((uint64_t)be32(b + 8 * group + 4) << 2) + 8 * i, entry, 8) || be32(entry + 4)) continue;
                const uint64_t partition = (uint64_t)be32(entry) << 2;
                if (!read(partition + 0x2B8, at, 4)) return false;
                return start_ = partition + ((uint64_t)be32(at) << 2), true;
            }
        }
        return false;
    }

    // `size` bytes of the partition's data. Neighbours that share a sector are not blamed for each other's damage.
    bool good(uint64_t start, uint32_t size) {
        for (uint64_t at = start & ~0x3FFull; at < start + size; at += 0x400) {
            if (const int64_t s = (int64_t)(at / kData); s != looked_) damaged_ = look((uint32_t)s), looked_ = s;
            if (damaged_ >> (at % kData / 0x400) & 1) return false;
        }
        return true;
    }

private:
    // a bit for each damaged one of its 31 parts
    uint32_t look(uint32_t sector) {
        constexpr uint32_t kAll = 0x7FFFFFFF;
        uint8_t sum[20];
        const auto is = [&](const uint8_t* data, size_t size, const uint8_t* wanted) { return sha1(data, size, sum), memcmp(sum, wanted, sizeof sum) == 0; };
        if (!read(start_ + (uint64_t)sector * kSector, sector_, kSector)) return kAll;
        uint32_t damaged = 0;
        for (int i = 0; i < 31; i++) damaged |= (uint32_t)!is(sector_ + kSums * (i + 1), kSums, sector_ + 20 * i) << i;
        const size_t of_group = sector / 64 * 20;
        const bool sums = is(sector_, 31 * 20, sector_ + 0x280 + 20 * (sector % 8)) && is(sector_ + 0x280, 8 * 20, sector_ + 0x340 + 20 * (sector / 8 % 8)) && of_group + 20 <= table_.size() &&
               is(sector_ + 0x340, 8 * 20, table_.data() + of_group);
        return sums ? damaged : kAll;
    }

    bool read(uint64_t at, uint8_t* to, size_t size) {
        std::string err;
        size_t done = 0;
        return guarded([&] {
            if (nod_seek(disc_.get(), (int64_t)at, 0) < 0) return;
            for (int64_t n = 1; done < size && n > 0;) if ((n = nod_read(disc_.get(), to + done, size - done)) > 0) done += (size_t)n;
        }, err) && done == size;
    }

    std::shared_ptr<NodHandle> disc_, game_;
    std::vector<uint8_t> table_;
    uint64_t start_ = 0;
    int64_t looked_ = -1;  // the sector in sector_
    uint32_t damaged_ = 0;
    uint8_t sector_[kSector];
};

}  // namespace

Checked check(std::string path, const std::string& work, const GoesOn& goes_on) {
    Checked result;
    std::string err;
    std::error_code e;
    std::unique_ptr<Image> image;
    std::unique_ptr<Partition> game;
    const auto stopped = [&] { return result.stopped || (result.stopped = !goes_on(0, 1)); };
    if (fs::exists(path + "/sys/boot.bin", e)) game = open_folder(path, err, &result.part);
    else if ((image = open_any(path, work, err, stopped))) game = image->partition(err);
    if (!game) {
        if (!result.stopped && result.part.empty()) result.why = err.empty() ? "unknown error" : err;
        LOG("[check] the game cannot be opened: %s", err.c_str());
        return result;
    }
    const auto sectors = std::make_unique<Sectors>();
    result.sums = image && sectors->open(path);
    uint64_t all = 0, done = 0;
    game->walk([&](const std::string&, uint64_t, uint32_t size) { return all += size, true; });
    std::vector<uint8_t> part(1 << 20);
    game->walk([&](const std::string& name, uint64_t start, uint32_t size) {
        for (uint32_t at = 0; at < size;) {
            if (!goes_on(done, all)) return result.stopped = true, false;
            const uint32_t n = std::min(size - at, (uint32_t)part.size());
            if (!(result.sums ? sectors->good(start + at, n) : game->read(start + at, n, part.data()))) return result.part = name[0] == '/' ? name.substr(1) : name, false;
            at += n, done += n;
        }
        return true;
    });
    // its drive may be gone since: then that part is not damaged
    if (std::string gone; !result.part.empty() && !(image ? Image::open(path, gone) != nullptr : open_folder(path, gone) != nullptr)) result.part = "", result.why = gone;
    if (!result.why.empty()) return LOG("[check] the game can't be opened any more: %s", result.why.c_str()), result;
    result.whole = result.part.empty() && !result.stopped;
    LOG("[check] the game is %s%s%s", result.stopped ? "not checked to the end" : result.whole ? "whole" : "damaged: ", result.part.c_str(), result.sums ? "" : ", without checksums");
    return result;
}

std::unique_ptr<Partition> Image::partition(std::string& err) const {
    auto partition = std::make_unique<ImagePartition>(game_);
    if (!partition->open(err)) return nullptr;
    return partition;
}

std::unique_ptr<Image> open_any(std::string& path, const std::string& work, std::string& err, const std::function<bool()>& stopped) {
    std::error_code e;
    if (auto image = Image::open(path, err)) {
        if (!work.empty() && !path.starts_with(work + "/")) fs::remove_all(work, e);
        return image;
    }
    const int given = open_file(path);
    if (work.empty() || (given < 0 && !fs::is_regular_file(path, e))) return nullptr;
    const int fd = given < 0 ? ::open(path.c_str(), O_RDONLY | O_CLOEXEC) : dup(given);
    if (fd < 0) return err = "cannot read " + path, nullptr;
    const std::string mark = mark_of(fd);
    auto image = mark.empty() ? nullptr : open_kept(mark, work, path);
    if (!image) {
        fs::remove_all(work, e);
        lseek(fd, 0, SEEK_SET);
        const std::string unfinished = work + "/unfinished";
        std::string folder;
        if (unpack_image(fd, unfinished, 0, folder, err, stopped)) {
            fs::rename(folder, work + "/" + kept_name(mark, folder), e);
            if (!e) image = open_kept(mark, work, path);
            if (!image) err = "cannot write to " + work;
        }
        fs::remove_all(image ? unfinished : work, e);
    }
    ::close(fd);
    return image;
}

}  // namespace disc
