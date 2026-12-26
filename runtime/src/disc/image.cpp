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


std::unique_ptr<Image> open_packed(std::string& path, const std::string& work, int depth, std::string& err) {
    if (auto image = Image::open(path, err)) return image;
    std::error_code e;
    const int given = open_file(path);
    if (given < 0 && !fs::is_regular_file(path, e)) return nullptr;
    const int fd = given < 0 ? ::open(path.c_str(), O_RDONLY | O_CLOEXEC) : dup(given);
    if (given >= 0) lseek(fd, 0, SEEK_SET);
    if (fd < 0) return err = "cannot read " + path, nullptr;
    const std::string folder = work + "/" + std::to_string(depth);
    fs::remove_all(folder, e);
    fs::create_directories(folder, e);
    const std::string why = unpack(fd, folder);
    ::close(fd);
    struct Unpacked {
        const std::string& folder;
        bool used = false;
        ~Unpacked() {
            std::error_code e;
            if (!used) fs::remove_all(folder, e);
        }
    } unpacked{folder};
    if (why == kNotAnArchive) return nullptr;  // and `err` says what is wrong with it as an image
    if (!why.empty()) return err = why, nullptr;
    // the largest first: the image, before notes and pictures beside it
    std::vector<std::pair<uint64_t, std::string>> files;
    for (fs::recursive_directory_iterator it(folder, e), end; !e && it != end; it.increment(e))
        if (it->is_regular_file(e)) files.push_back({it->file_size(e), it->path().string()});
    std::sort(files.rbegin(), files.rend());
    err = "no disc image in this archive";
    for (auto& [size, name] : files) {
        std::string at = name, reason;
        auto image = depth < 2 ? open_packed(at, work, depth + 1, reason) : Image::open(at, reason);
        if (!image) continue;
        path = at;
        unpacked.used = true;
        return image;
    }
    return nullptr;
}

}  // namespace

std::unique_ptr<Partition> Image::partition(std::string& err) const {
    auto partition = std::make_unique<ImagePartition>(game_);
    if (!partition->open(err)) return nullptr;
    return partition;
}

std::unique_ptr<Image> open_any(std::string& path, const std::string& work, std::string& err) { return open_packed(path, work, 0, err); }

}  // namespace disc
