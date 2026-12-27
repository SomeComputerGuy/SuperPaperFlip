#include "pictures.h"

#include <algorithm>
#include <cstring>
#include <filesystem>

#ifdef _WIN32
#include <io.h>
#define fseeko _fseeki64
#define fsync _commit
#define fileno _fileno
#else
#include <unistd.h>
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
    uint16_t w, smaller, h, rules;
    uint32_t size, kind;
};

static_assert(sizeof(FileHead) == 16 && sizeof(RecordHead) == 24);

// the list: a head, then a line for each record that still counts
struct ListLine {
    RecordHead record;
    uint64_t at;
};
struct ListHead {
    FileHead file;
    uint64_t end;
    ListLine last;  // tells whether it is the list of this file
};
constexpr int kListEvery = 512;

std::string list_of(const std::string& path) { return path + ".list"; }

// FNV-1a: stays the same, unlike std::hash
uint64_t name_of(const std::string& s) {
    uint64_t h = 0xcbf29ce484222325;
    for (const char c : s) h = (h ^ uint8_t(c)) * 0x100000001b3;
    return h;
}

}  // namespace

enum class Pictures::Record : uint32_t { Picture = 0x31434950, Begun, GivenBack, Finished, Unable, Again };

std::filesystem::path path_of(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

FILE* open_file(const std::string& path, const char* how) {
#ifdef _WIN32
    return _wfopen(path_of(path).c_str(), std::wstring(how, how + std::char_traits<char>::length(how)).c_str());
#else
    return fopen(path.c_str(), how);
#endif
}

Pictures::~Pictures() {
    if (writes_ && unlisted_) write_list();
    if (file_) fclose(file_);
}

bool Pictures::take_over(uint64_t size) {
    FileHead head;
    if (fread(&head, sizeof head, 1, file_) != 1 || head.magic != kMagic || head.version != kVersion) return false;
    packing_ = head.packing;
    end_ = sizeof head;
    take_list(size);
    for (RecordHead r; end_ + sizeof r <= size;) {
        if (fseeko(file_, (long long)end_, SEEK_SET) || fread(&r, sizeof r, 1, file_) != 1) break;
        const auto kind = Record(r.kind);
        if (kind < Record::Picture || kind > Record::Again || r.w > 4096 || r.h > 4096 || r.smaller > 16) break;
        const uint64_t next = end_ + sizeof r + r.size;
        if (next > size) break;  // the app was closed while it was written
        if (kind == Record::Picture) entries_[r.name] = {end_ + sizeof r, r.size, r.w, r.h, r.smaller, r.rules};
        if (kind == Record::GivenBack && !r.name) free_.emplace(r.size, end_);
        note(kind, r.name);
        last_ = end_, end_ = next, unlisted_++;
    }
    return true;
}

void Pictures::take_list(uint64_t size) {
    std::error_code none;
    const uint64_t bytes = std::filesystem::file_size(path_of(list_of(path_)), none);
    if (none || bytes < sizeof(ListHead) || (bytes - sizeof(ListHead)) % sizeof(ListLine)) return;
    FILE* f = open_file(list_of(path_), "rb");
    if (!f) return;
    ListHead head;
    std::vector<ListLine> lines((bytes - sizeof head) / sizeof(ListLine));
    const bool read = fread(&head, sizeof head, 1, f) == 1 && fread(lines.data(), sizeof(ListLine), lines.size(), f) == lines.size();
    fclose(f);
    RecordHead last;
    if (!read || head.file.magic != kMagic || head.file.version != kVersion || head.file.packing != packing_ || head.end > size || head.last.at + sizeof last + head.last.record.size != head.end ||
        fseeko(file_, (long long)head.last.at, SEEK_SET) || fread(&last, sizeof last, 1, file_) != 1 || memcmp(&last, &head.last.record, sizeof last))
        return;
    for (const ListLine& l : lines) {
        if (Record(l.record.kind) == Record::Picture) entries_[l.record.name] = {l.at, l.record.size, l.record.w, l.record.h, l.record.smaller, l.record.rules};
        note(Record(l.record.kind), l.record.name);
    }
    end_ = head.end, last_ = head.last.at;
}

void Pictures::write_list() {
    ListHead head{{kMagic, kVersion, packing_, 0}, end_, {{}, last_}};
    if (!last_ || fseeko(file_, (long long)last_, SEEK_SET) || fread(&head.last.record, sizeof(RecordHead), 1, file_) != 1) return;
    std::vector<ListLine> lines;
    for (const auto& [name, e] : entries_) lines.push_back({{name, uint16_t(e.w), uint16_t(e.smaller), uint16_t(e.h), uint16_t(e.rules), e.size, uint32_t(Record::Picture)}, e.at});
    for (const auto& [notes, kind] : {std::pair{&begun_, Record::Begun}, {&unable_, Record::Unable}})
        for (const auto& [name, times] : *notes) lines.insert(lines.end(), size_t(times), {{name, 0, 0, 0, 0, 0, uint32_t(kind)}, 0});
    for (const uint64_t name : finished_) lines.push_back({{name, 0, 0, 0, 0, 0, uint32_t(Record::Finished)}, 0});
    const std::string path = list_of(path_), made = path + ".new";
    FILE* f = open_file(made, "wb");
    if (!f) return;
    bool written = fwrite(&head, sizeof head, 1, f) == 1 && fwrite(lines.data(), sizeof(ListLine), lines.size(), f) == lines.size();
    written = !fclose(f) && written;
    std::error_code none;
    if (written) std::filesystem::rename(path_of(made), path_of(path), none);
    if (!written || none) std::filesystem::remove(path_of(made), none);
    unlisted_ = 0, list_there_ = true;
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
        case Record::Again: unable_.clear(); break;
    }
}

bool Pictures::write(Record kind, uint64_t name, uint32_t w, uint32_t h, const std::vector<uint8_t>& stored, uint32_t smaller, uint32_t rules) {
    const std::scoped_lock lock(mutex_);
    const RecordHead head{name, uint16_t(w), uint16_t(smaller), uint16_t(h), uint16_t(rules), uint32_t(stored.size()), uint32_t(kind)};
    if (fseeko(file_, (long long)end_, SEEK_SET) || fwrite(&head, sizeof head, 1, file_) != 1 || (!stored.empty() && fwrite(stored.data(), stored.size(), 1, file_) != 1) || fflush(file_)) return false;
    if (kind == Record::Picture) entries_[name] = {end_ + sizeof head, head.size, w, h, smaller, rules};
    note(kind, name);
    last_ = end_, end_ += sizeof head + stored.size();
    if (++unlisted_ >= kListEvery) write_list();
    return true;
}

// Puts a picture that is there already into its old place or another one that became free, or else at the end. The head comes last and
// only when the picture is on the disk: until then the old one counts, so that the picture is drawn again.
bool Pictures::replace(uint64_t name, uint32_t w, uint32_t h, const std::vector<uint8_t>& stored, uint32_t smaller, uint32_t rules) {
    const std::scoped_lock lock(mutex_);
    constexpr uint32_t kHead = sizeof(RecordHead);
    const auto at = [&](uint64_t place) { return !fseeko(file_, (long long)place, SEEK_SET); };
    const auto put = [&](const void* data, size_t size) { return !size || fwrite(data, size, 1, file_) == 1; };
    const auto nothing = [](uint32_t size) { return RecordHead{0, 0, 0, 0, 0, size, uint32_t(Record::GivenBack)}; };
    const auto old = entries_.find(name);
    RecordHead was;
    if (old == entries_.end() || !at(old->second.at - kHead) || fread(&was, kHead, 1, file_) != 1 || was.name != name || was.kind != uint32_t(Record::Picture)) return false;
    if (list_there_) {  // it tells of the old one
        std::error_code none;
        std::filesystem::remove(path_of(list_of(path_)), none);
        if (none) return false;
        list_there_ = false;
    }
    const uint32_t size = uint32_t(stored.size());
    const auto fits = [&](uint32_t room) { return room == size || room >= size + kHead; };
    const uint64_t before = old->second.at - kHead;
    uint64_t place = end_;
    uint32_t room = size;
    if (fits(was.size)) place = before, room = was.size;
    else if (const auto f = std::ranges::find_if(free_, [&](const auto& free) { return fits(free.first); }); f != free_.end()) room = f->first, place = f->second, free_.erase(f);
    const uint32_t rest = room - size;
    const RecordHead head{name, uint16_t(w), uint16_t(smaller), uint16_t(h), uint16_t(rules), size, uint32_t(Record::Picture)}, left = nothing(rest - kHead);
    unlisted_++;
    if (!at(place + kHead) || !put(stored.data(), size) || (rest && !put(&left, kHead)) || fflush(file_) || fsync(fileno(file_)) || !at(place) || !put(&head, kHead) || fflush(file_)) return false;
    if (rest) free_.emplace(rest - kHead, place + kHead + size);
    if (rest && last_ == place) last_ = place + kHead + size;
    if (place == end_) last_ = place, end_ += kHead + size;
    if (place != before) {
        const RecordHead gone = nothing(was.size);
        if (fsync(fileno(file_)) || !at(before) || !put(&gone, kHead) || fflush(file_)) return false;
        free_.emplace(was.size, before);
    }
    old->second = {place + kHead, size, w, h, smaller, rules};
    note(Record::Picture, name);
    if (unlisted_ >= kListEvery) write_list();
    return true;
}

std::shared_ptr<Pictures> Pictures::open(const std::string& path) {
    std::error_code none;
    const uint64_t size = std::filesystem::file_size(path_of(path), none);
    std::shared_ptr<Pictures> f(new Pictures);
    f->path_ = path;
    if (none || !(f->file_ = open_file(path, "rb")) || !f->take_over(size)) return nullptr;
    return f;
}

std::shared_ptr<Pictures> Pictures::make(const std::string& path, std::optional<Packing> packing) {
    std::error_code none;
    const uint64_t size = std::filesystem::file_size(path_of(path), none);
    std::shared_ptr<Pictures> f(new Pictures);
    f->path_ = path;
    if (!none && (f->file_ = open_file(path, "r+b")) && f->take_over(size) && (!packing || f->packing_ == *packing)) {
        if (f->end_ < size) std::filesystem::resize_file(path_of(path), f->end_, none);  // the rest is half a record
        f->writes_ = true;
        return none ? nullptr : f;
    }
    f.reset(new Pictures);
    f->path_ = path;
    f->writes_ = true;
    f->packing_ = packing.value_or(Packing::BC7);
    const FileHead head{kMagic, kVersion, f->packing_, 0};
    f->end_ = sizeof head;
    if (!(f->file_ = open_file(path, "w+b")) || fwrite(&head, sizeof head, 1, f->file_) != 1 || fflush(f->file_)) return nullptr;
    return f;
}

void Pictures::remove(const std::string& path) {
    std::error_code none;
    std::filesystem::remove(path_of(path), none);
    std::filesystem::remove(path_of(list_of(path)), none);
}

uint64_t Pictures::outdated(const std::string& path) {
    std::error_code none;
    const uint64_t size = std::filesystem::file_size(path_of(path), none);
    return none || open(path) ? 0 : size;
}

std::optional<Pictures::Entry> Pictures::find(uint64_t texture) const {
    const std::scoped_lock lock(mutex_);
    const auto e = entries_.find(texture);
    return e == entries_.end() ? std::nullopt : std::optional(e->second);
}

std::vector<uint64_t> Pictures::textures() const {
    const std::scoped_lock lock(mutex_);
    std::vector<uint64_t> all;
    for (const auto& [texture, e] : entries_) all.push_back(texture);
    return all;
}

std::vector<uint8_t> Pictures::read(const Entry& e) const {
    std::vector<uint8_t> stored(e.size), out(packed_bytes(e.w * kTimes, e.h * kTimes, kLevels + e.smaller));
    {
        const std::scoped_lock lock(mutex_);
        if (!stored.empty() && (fseeko(file_, (long long)e.at, SEEK_SET) || fread(stored.data(), stored.size(), 1, file_) != 1)) return {};
    }
    if (!with_empty(stored, packing_, out)) return {};
    return out;
}

bool Pictures::add(uint64_t texture, uint32_t w, uint32_t h, const std::vector<uint8_t>& levels, uint32_t smaller, uint32_t rules) {
    const std::vector<uint8_t> stored = without_empty(levels);
    return replace(texture, w, h, stored, smaller, rules) || write(Record::Picture, texture, w, h, stored, smaller, rules);
}
bool Pictures::begin(uint64_t texture) { return write(Record::Begun, texture); }
bool Pictures::give_back(uint64_t texture) { return write(Record::GivenBack, texture); }
int Pictures::deaths(uint64_t texture) const {
    const std::scoped_lock lock(mutex_);
    const auto b = begun_.find(texture);
    return b == begun_.end() ? 0 : b->second;
}
bool Pictures::finish(const std::string& version) { return write(Record::Finished, name_of(version)); }
bool Pictures::finished(const std::string& version) const { return finished_.contains(name_of(version)); }
bool Pictures::failed(const std::string& with, bool certain) { return write(Record::Unable, name_of(with)) && (!certain || write(Record::Unable, name_of(with))); }
bool Pictures::gave_up(const std::string& with) const {
    const auto u = unable_.find(name_of(with));
    return u != unable_.end() && u->second > 1;
}

bool Pictures::trying(const std::string& with) { return begin(name_of(with)); }
void Pictures::tried(const std::string& with) {
    while (ended_by(with) && give_back(name_of(with))) {}
}
int Pictures::ended_by(const std::string& with) const { return deaths(name_of(with)); }
bool Pictures::try_again() { return write(Record::Again, 0); }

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
