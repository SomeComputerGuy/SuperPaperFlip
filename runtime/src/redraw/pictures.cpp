#include "pictures.h"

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
struct RecordHead {
    uint64_t name;  // the texture's, or that of what a note is about
    uint32_t w, h, size, kind;
};

// FNV-1a: stays the same, unlike std::hash
uint64_t name_of(const std::string& s) {
    uint64_t h = 0xcbf29ce484222325;
    for (const char c : s) h = (h ^ uint8_t(c)) * 0x100000001b3;
    return h;
}

}  // namespace

enum class Pictures::Record : uint32_t { Picture = 0x31434950, Begun, GivenBack, Finished, Unable };

std::filesystem::path path_of(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

FILE* open_file(const std::string& path, const char* how) {
#ifdef _WIN32
    return _wfopen(path_of(path).c_str(), std::wstring(how, how + std::char_traits<char>::length(how)).c_str());
#else
    return fopen(path.c_str(), how);
#endif
}

Pictures::~Pictures() {
    if (file_) fclose(file_);
}

bool Pictures::take_over(uint64_t size) {
    FileHead head;
    if (fread(&head, sizeof head, 1, file_) != 1 || head.magic != kMagic || head.version != kVersion) return false;
    packing_ = head.packing;
    end_ = sizeof head;
    for (RecordHead r; end_ + sizeof r <= size;) {
        if (fseeko(file_, (long long)end_, SEEK_SET) || fread(&r, sizeof r, 1, file_) != 1) break;
        const auto kind = Record(r.kind);
        if (kind < Record::Picture || kind > Record::Unable || r.w > 4096 || r.h > 4096) break;
        const uint64_t next = end_ + sizeof r + r.size;
        if (next > size) break;  // the app was closed while it was written
        if (kind == Record::Picture) entries_[r.name] = {end_ + sizeof r, r.size, r.w, r.h};
        note(kind, r.name);
        end_ = next;
    }
    return true;
}

void Pictures::note(Record kind, uint64_t name) {
    switch (kind) {
        case Record::Begun: begun_[name]++; break;
        case Record::GivenBack:
            if (const auto b = begun_.find(name); b != begun_.end() && !--b->second) begun_.erase(b);
            break;
        case Record::Picture: begun_.erase(name); break;
        case Record::Finished: finished_.insert(name); break;
        case Record::Unable: unable_[name]++; break;
    }
}

bool Pictures::write(Record kind, uint64_t name, uint32_t w, uint32_t h, const std::vector<uint8_t>& stored) {
    const std::scoped_lock lock(mutex_);
    const RecordHead head{name, w, h, uint32_t(stored.size()), uint32_t(kind)};
    if (fseeko(file_, (long long)end_, SEEK_SET) || fwrite(&head, sizeof head, 1, file_) != 1 || (!stored.empty() && fwrite(stored.data(), stored.size(), 1, file_) != 1) || fflush(file_)) return false;
    if (kind == Record::Picture) entries_[name] = {end_ + sizeof head, head.size, w, h};
    note(kind, name);
    end_ += sizeof head + stored.size();
    return true;
}

std::shared_ptr<Pictures> Pictures::open(const std::string& path) {
    std::error_code none;
    const uint64_t size = std::filesystem::file_size(path_of(path), none);
    std::shared_ptr<Pictures> f(new Pictures);
    if (none || !(f->file_ = open_file(path, "rb")) || !f->take_over(size)) return nullptr;
    return f;
}

std::shared_ptr<Pictures> Pictures::make(const std::string& path, std::optional<Packing> packing) {
    std::error_code none;
    const uint64_t size = std::filesystem::file_size(path_of(path), none);
    std::shared_ptr<Pictures> f(new Pictures);
    if (!none && (f->file_ = open_file(path, "r+b")) && f->take_over(size) && (!packing || f->packing_ == *packing)) {
        if (f->end_ < size) std::filesystem::resize_file(path_of(path), f->end_, none);  // the rest is half a record
        return none ? nullptr : f;
    }
    f.reset(new Pictures);
    f->packing_ = packing.value_or(Packing::BC7);
    const FileHead head{kMagic, kVersion, f->packing_, 0};
    f->end_ = sizeof head;
    if (!(f->file_ = open_file(path, "w+b")) || fwrite(&head, sizeof head, 1, f->file_) != 1 || fflush(f->file_)) return nullptr;
    return f;
}

void Pictures::remove(const std::string& path) {
    std::error_code none;
    std::filesystem::remove(path_of(path), none);
}

const Pictures::Entry* Pictures::find(uint64_t texture) const {
    const std::scoped_lock lock(mutex_);
    const auto e = entries_.find(texture);
    return e == entries_.end() ? nullptr : &e->second;
}

std::vector<uint8_t> Pictures::read(const Entry& e) const {
    std::vector<uint8_t> stored(e.size), out(packed_bytes(e.w * kTimes, e.h * kTimes, kLevels));
    {
        const std::scoped_lock lock(mutex_);
        if (!stored.empty() && (fseeko(file_, (long long)e.at, SEEK_SET) || fread(stored.data(), stored.size(), 1, file_) != 1)) return {};
    }
    if (!with_empty(stored, packing_, out)) return {};
    return out;
}

bool Pictures::add(uint64_t texture, uint32_t w, uint32_t h, const std::vector<uint8_t>& levels) { return write(Record::Picture, texture, w, h, without_empty(levels)); }
bool Pictures::begin(uint64_t texture) { return write(Record::Begun, texture); }
bool Pictures::give_back(uint64_t texture) { return write(Record::GivenBack, texture); }
int Pictures::deaths(uint64_t texture) const {
    const std::scoped_lock lock(mutex_);
    const auto b = begun_.find(texture);
    return b == begun_.end() ? 0 : b->second;
}
bool Pictures::finish(const std::string& version) { return write(Record::Finished, name_of(version)); }
bool Pictures::finished(const std::string& version) const { return finished_.contains(name_of(version)); }
bool Pictures::failed(const std::string& chip) { return write(Record::Unable, name_of(chip)); }
bool Pictures::gave_up(const std::string& chip) const {
    const auto u = unable_.find(name_of(chip));
    return u != unable_.end() && u->second > 1;
}

Reader::Reader(std::shared_ptr<const Pictures> pictures) : pictures_(std::move(pictures)), thread_([this] { work(); }) {}

Reader::~Reader() {
    {
        const std::scoped_lock lock(mutex_);
        ends_ = true;
    }
    filled_.notify_one();
    thread_.join();
}

std::future<std::vector<uint8_t>> Reader::read(const Pictures::Entry& e) {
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
        o.done.set_value(pictures_->read(o.entry));
    }
}

}  // namespace redraw
