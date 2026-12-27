#include "figures.h"

#include <filesystem>

#ifdef _WIN32
#define fseeko _fseeki64
#endif

namespace redraw {
namespace {

constexpr uint32_t kMagic = 0x53465053;

struct FileHead {
    uint32_t magic, version;
    Packing packing;
    uint32_t reserved;
};
struct EntryHead {
    uint64_t texture;
    uint32_t w, h, size, reserved;
};

}  // namespace

std::filesystem::path path_of(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

FILE* open_file(const std::string& path, const char* how) {
#ifdef _WIN32
    return _wfopen(path_of(path).c_str(), std::wstring(how, how + std::char_traits<char>::length(how)).c_str());
#else
    return fopen(path.c_str(), how);
#endif
}

Figures::~Figures() {
    if (file_) fclose(file_);
}

bool Figures::take_over(uint64_t size) {
    FileHead head;
    if (fread(&head, sizeof head, 1, file_) != 1 || head.magic != kMagic || head.version != kVersion) return false;
    packing_ = head.packing;
    end_ = sizeof head;
    for (EntryHead e; end_ + sizeof e <= size; ) {
        if (fseeko(file_, (long long)end_, SEEK_SET) || fread(&e, sizeof e, 1, file_) != 1 || !e.w || !e.h || e.w > 4096 || e.h > 4096) break;
        const uint64_t next = end_ + sizeof e + e.size;
        if (next > size) break;  // the app was closed while it was written
        entries_[e.texture] = {end_ + sizeof e, e.size, e.w, e.h};
        end_ = next;
    }
    return true;
}

std::shared_ptr<Figures> Figures::open(const std::string& path) {
    std::error_code none;
    const uint64_t size = std::filesystem::file_size(path_of(path), none);
    std::shared_ptr<Figures> f(new Figures);
    if (none || !(f->file_ = open_file(path, "rb")) || !f->take_over(size)) return nullptr;
    return f;
}

std::shared_ptr<Figures> Figures::make(const std::string& path, Packing packing) {
    std::error_code none;
    const uint64_t size = std::filesystem::file_size(path_of(path), none);
    std::shared_ptr<Figures> f(new Figures);
    if (!none && (f->file_ = open_file(path, "r+b")) && f->take_over(size) && f->packing_ == packing) return f;
    f.reset(new Figures);
    const FileHead head{kMagic, kVersion, packing, 0};
    f->packing_ = packing;
    f->end_ = sizeof head;
    if (!(f->file_ = open_file(path, "w+b")) || fwrite(&head, sizeof head, 1, f->file_) != 1) return nullptr;
    return f;
}

const Figures::Entry* Figures::find(uint64_t texture) const {
    const auto e = entries_.find(texture);
    return e == entries_.end() ? nullptr : &e->second;
}

std::vector<uint8_t> Figures::read(const Entry& e) const {
    std::vector<uint8_t> stored(e.size), out(packed_bytes(e.w * kTimes, e.h * kTimes, kLevels));
    {
        const std::scoped_lock lock(mutex_);
        if (fseeko(file_, (long long)e.at, SEEK_SET) || fread(stored.data(), stored.size(), 1, file_) != 1) return {};
    }
    if (!with_empty(stored, packing_, out)) return {};
    return out;
}

bool Figures::add(uint64_t texture, uint32_t w, uint32_t h, const std::vector<uint8_t>& levels) {
    const std::scoped_lock lock(mutex_);
    const std::vector<uint8_t> stored = without_empty(levels);
    const EntryHead head{texture, w, h, uint32_t(stored.size()), 0};
    if (fseeko(file_, (long long)end_, SEEK_SET) || fwrite(&head, sizeof head, 1, file_) != 1 || fwrite(stored.data(), stored.size(), 1, file_) != 1 || fflush(file_)) return false;
    entries_[texture] = {end_ + sizeof head, head.size, w, h};
    end_ += sizeof head + stored.size();
    return true;
}

Reader::Reader(std::shared_ptr<const Figures> figures) : figures_(std::move(figures)), thread_([this] { work(); }) {}

Reader::~Reader() {
    {
        const std::scoped_lock lock(mutex_);
        ends_ = true;
    }
    filled_.notify_one();
    thread_.join();
}

std::future<std::vector<uint8_t>> Reader::read(const Figures::Entry& e) {
    const std::scoped_lock lock(mutex_);
    std::future<std::vector<uint8_t>> made = orders_.emplace_back(Order{e, {}}).done.get_future();
    filled_.notify_one();
    return made;
}

void Reader::work() {
    for (;;) {
        std::unique_lock lock(mutex_);
        filled_.wait(lock, [this] { return ends_ || !orders_.empty(); });
        if (ends_) return;
        Order o = std::move(orders_.front());
        orders_.pop_front();
        lock.unlock();
        o.done.set_value(figures_->read(o.entry));
    }
}

}  // namespace redraw
