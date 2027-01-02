#include "folders.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <fstream>
#include <limits>

#define XXH_INLINE_ALL
#define XXH_FORCE_MEMORY_ACCESS 0  // as in gx/hash.h
#include "../third_party/zstd/lib/common/xxhash.h"
#include "platform.h"
#include "runtime.h"
#include "state_names.h"
#include "system/save_file.h"


namespace fs = std::filesystem;

namespace folders {
namespace {

constexpr const char *kNames[kKinds] = {"save", "states",
#ifdef __ANDROID__
                                                        "settings.properties"};
#else
                                                        "settings"};
#endif
constexpr const char *kCopying = "-copying", *kOrders = "at-start";
constexpr const char *kJob = "job", *kPart = "part", *kAside = "aside", *kOld = "old", *kLeft = "left";
constexpr size_t kBuffer = 1 << 20;

// in the folder of the saves: those of each version of the game, and what backup.cpp keeps beside them
bool a_game(const std::string& name) { return name == "R8PE" || name == "R8PP" || name == "R8PJ" || name == "R8PK"; }
bool of_saves(const std::string& name) { return a_game(name) || console::save_file::is_earlier(name) || name == "restored" || name == "restoring" || name == "restore-done"; }

std::vector<fs::path> tops(const fs::path& at, bool& ok) {
    std::vector<fs::path> found;
    std::error_code e;
    fs::directory_iterator it(at, e), end;
    ok = !e || !fs::exists(at, e);
    for (; !e && it != end; it.increment(e))
        if (of_saves(it->path().filename().string())) found.push_back(it->path().filename());
    ok = ok && !e;
    return found;
}

bool away(const fs::path& path) { return g_away && g_away(path); }

bool is_old(const std::string& key) { return key == kOld || key == kLeft; }

size_t path_of(const std::string& key, const std::string& value) {
    size_t at = 0;
    for (int bars = key == kJob ? 2 : key == kPart || is_old(key) ? 1 : 0; bars > 0 && at != value.npos; bars--)
        if ((at = value.find('|', at)) != value.npos) at++;
    return std::min(at, value.size());
}

fs::path plus(fs::path path, const std::string& ending) {
    path += ending;
    return path;
}

// "R8PE/wiimario00", as path below the folder of the saves
bool a_save(const fs::path& file) { return a_game(file.begin()->string()) && file.has_parent_path() && !file.parent_path().has_parent_path() && console::save_file::is_one(file.filename().string()); }

bool below(const fs::path& top, const fs::path& prefix, std::vector<fs::path>& out) {
    std::error_code e;
    if (!fs::is_directory(top, e)) return !fs::exists(top, e) && !e;
    fs::recursive_directory_iterator it(top, fs::directory_options::follow_directory_symlink, e), end;
    for (; !e && it != end; it.increment(e)) {
        std::error_code f;
        if (it->is_directory(f)) continue;
        if (f) return false;
        out.push_back(prefix / it->path().lexically_relative(top));
    }
    return !e;
}

bool list(Kind kind, const fs::path& at, std::vector<fs::path>& out) {
    if (away(at)) return false;
    std::error_code e;
    bool ok = true;
    if (kind == Kind::Settings) {
        if (fs::is_regular_file(at, e)) out.push_back({});
    } else if (kind == Kind::Save) {
        for (const fs::path& top : tops(at, ok)) ok = below(at / top, top, out) && ok;
    } else {
        fs::directory_iterator it(at, e), end;
        ok = !e || !fs::exists(at, e);
        for (; !e && it != end; it.increment(e))
            if (belongs(kind, it->path().filename())) out.push_back(it->path().filename());
        ok = ok && !e;
    }
    std::sort(out.begin(), out.end());
    return ok;
}

fs::path in(const fs::path& at, const fs::path& file) { return file.empty() ? at : at / file; }

class File {
public:
    File(const fs::path& path, int flags) : fd_(::open(path.string().c_str(), flags | O_CLOEXEC, 0666)) {}
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    explicit operator bool() const { return fd_ >= 0; }
    int fd() const { return fd_; }
    bool close() {
        const int fd = fd_;
        fd_ = -1;
        return fd < 0 || ::close(fd) == 0;
    }
    ssize_t read(char* to, size_t n) const {
        size_t got = 0;
        while (got < n) {
            const auto r = ::read(fd_, to + got, (unsigned)(n - got));
            if (r < 0 && errno == EINTR) continue;
            if (r < 0) return -1;
            if (!r) break;
            got += (size_t)r;
        }
        return (ssize_t)got;
    }
    bool write(const char* from, size_t n) const {
        while (n) {
            const auto r = ::write(fd_, from, (unsigned)n);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) return false;
            from += r;
            n -= (size_t)r;
        }
        return true;
    }

private:
    int fd_;
};

struct Counter {
    const Copy& job;
    uint64_t done = 0, total = 0;
    bool add(uint64_t n) {
        done += n;
        return !job.progress || job.progress(done, total);
    }
};

// of a file before it is copied; sum is added then
struct Source {
    uint64_t size = 0, sum = 0;
    fs::file_time_type time;
};

bool look(const fs::path& file, Source& out) {
    std::error_code e, f;
    out.size = fs::file_size(file, e);
    out.time = fs::last_write_time(file, f);
    return !e && !f;
}

Result copy_file(const fs::path& from, const fs::path& to, Source& source, std::vector<char>& part, Counter& count) {
    const File a(from, O_RDONLY);
    File b(to, O_WRONLY | O_CREAT | O_TRUNC);
    if (!a || !b) return errno == ENOSPC ? Result::NoSpace : Result::NotWritten;
#ifdef __APPLE__
    fcntl(b.fd(), F_NOCACHE, 1);  // so that the check reads from the disk
#endif
    XXH64_state_t sum;
    XXH64_reset(&sum, 0);
    for (;;) {
        const ssize_t n = a.read(part.data(), part.size());
        if (n < 0) return Result::NotWritten;
        if (!n) break;
        XXH64_update(&sum, part.data(), (size_t)n);
        if (!b.write(part.data(), (size_t)n)) return errno == ENOSPC ? Result::NoSpace : Result::NotWritten;
        if (!count.add((uint64_t)n)) return Result::Stopped;
    }
    if (platform::flush(b.fd()) != 0) return errno == ENOSPC ? Result::NoSpace : Result::NotWritten;
#ifdef __linux__
    posix_fadvise(b.fd(), 0, 0, POSIX_FADV_DONTNEED);
#endif
    if (!b.close()) return errno == ENOSPC ? Result::NoSpace : Result::NotWritten;
    source.sum = XXH64_digest(&sum);
    std::error_code e;
    fs::last_write_time(to, source.time, e);
    return Result::Done;
}

Result check(const fs::path& file, const Source& source, std::vector<char>& part, Counter& count) {
    const File a(file, O_RDONLY);
    if (!a) return Result::Different;
    XXH64_state_t sum;
    XXH64_reset(&sum, 0);
    uint64_t size = 0;
    for (;;) {
        const ssize_t n = a.read(part.data(), part.size());
        if (n < 0) return Result::Different;
        if (!n) return size == source.size && XXH64_digest(&sum) == source.sum ? Result::Done : Result::Different;
        XXH64_update(&sum, part.data(), (size_t)n);
        size += (uint64_t)n;
        if (!count.add((uint64_t)n)) return Result::Stopped;
    }
}

std::string stamp() {
    const time_t now = time(nullptr);
    struct tm t;
    char out[32];
    localtime_r(&now, &t);
    strftime(out, sizeof out, "%Y%m%d-%H%M%S", &t);
    return out;
}

fs::path free_name(Kind kind, const fs::path& at) {
    std::error_code e;
    const std::string base = std::string(name(kind)) + "-before-" + stamp();
    fs::path free = at.parent_path() / base;
    for (int i = 2; fs::exists(free, e); i++) free = at.parent_path() / (base + "-" + std::to_string(i));
    return free;
}

bool set_aside(const fs::path& at, const fs::path& aside, fs::path& kept) {
    std::error_code e;
    if (!fs::exists(at, e)) return !e;
    if (fs::is_directory(at, e) && fs::is_empty(at, e) && !e) return fs::remove(at, e);
    kept = aside;
    fs::rename(at, kept, e);
    return !e;
}

Result copy_all(Copy& job, const fs::path& made, const std::vector<fs::path>& files) {
    std::error_code e;
    Counter count{job};
    std::vector<Source> sources(files.size());
    for (size_t i = 0; i < files.size(); i++) {
        if (!look(in(job.from, files[i]), sources[i])) return Result::NotWritten;
        count.total += sources[i].size;
    }
    const fs::path base = job.to.parent_path();
    job.need = count.total + kSpare;
    const auto space = fs::space(base, e);
    if (e) return Result::NotWritten;
    job.free = space.available;
    if (job.free < job.need) return Result::NoSpace;
    count.total *= 2;
    if (job.kind != Kind::Settings && !fs::create_directory(made, e)) return Result::NotWritten;
    std::vector<char> part(kBuffer);
    for (size_t i = 0; i < files.size(); i++) {
        const fs::path to = in(made, files[i]);
        fs::create_directories(to.parent_path(), e);
        if (const Result r = copy_file(in(job.from, files[i]), to, sources[i], part, count); r != Result::Done) return r;
    }
    if (job.kind != Kind::Settings) {
        for (fs::recursive_directory_iterator it(made, e), end; !e && it != end; it.increment(e))
            if (it->is_directory(e)) sync(it->path());
        sync(made);
    }
    for (size_t i = 0; i < files.size(); i++)
        if (const Result r = check(in(made, files[i]), sources[i], part, count); r != Result::Done) return r;
    for (size_t i = 0; i < files.size(); i++)  // last: one that was changed meanwhile is not what was copied
        if (Source now; !look(in(job.from, files[i]), now) || now.size != sources[i].size || now.time != sources[i].time) return Result::Different;
    return Result::Done;
}

Result fill(Copy& job, const fs::path& made) {
    std::vector<fs::path> files, now, copied;
    if (!list(job.kind, job.from, files)) return Result::NotWritten;
    if (const Result r = copy_all(job, made, files); r != Result::Done) return r;
    return list(job.kind, job.from, now) && list(job.kind, made, copied) && now == files && copied == files ? Result::Done : Result::Different;
}

// What is not the app's goes on to `to`; a folder that is empty then goes away.
void move_others(Kind kind, const fs::path& from, const fs::path& to) {
    std::vector<fs::path> others;
    std::error_code e;
    for (fs::directory_iterator it(from, e), end; !e && it != end; it.increment(e))
        if (!belongs(kind, it->path().filename())) others.push_back(it->path().filename());
    for (const fs::path& other : others)
        if (!fs::exists(to / other, e) && !e) fs::rename(from / other, to / other, e);
    fs::remove(from, e);
}

// The app's own files, one by one where they are: others may be beside them. false: some are still there, or out of reach.
bool clear(Kind kind, const fs::path& at) {
    if (away(at)) return false;
    std::error_code e;
    if (!fs::exists(at, e)) return !e && fs::exists(at.parent_path(), e);  // a card that was taken out still has them
    if (kind == Kind::Settings) return fs::remove(at, e);
    const auto left = [&](bool& read) {
        std::vector<fs::path> files;
        if (kind == Kind::Save) return tops(at, read);
        read = list(kind, at, files);
        std::error_code f;
        for (fs::directory_iterator it(at, f), end; !f && it != end; it.increment(f))
            if (states::is_unfinished(it->path().filename().string())) files.push_back(it->path().filename());
        read = read && !f;
        return files;
    };
    bool read = true;
    for (const fs::path& f : left(read)) fs::remove_all(at / f, e);
    return left(read).empty() && read && fs::exists(at, e);
}

}  // namespace

bool (*g_away)(const fs::path& path) = nullptr;

const char* name(Kind kind) { return kNames[(int)kind]; }

bool belongs(Kind kind, const fs::path& file) {
    const std::string n = file.generic_string();
    if (kind == Kind::Save) return file.begin() != file.end() && of_saves(file.begin()->string());
    if (kind == Kind::Settings) return n == name(kind);
    return states::is_file(n);
}

bool holds(Kind kind, const fs::path& at) {
    std::vector<fs::path> files;
    list(kind, at, files);
    return kind == Kind::Save ? std::any_of(files.begin(), files.end(), a_save) : !files.empty();
}

bool same(const fs::path& a, const fs::path& b) {
    if (away(a) || away(b)) return a.lexically_normal() == b.lexically_normal();
    std::error_code e;
    if (fs::equivalent(a, b, e) && !e) return true;
    const fs::path x = fs::weakly_canonical(a, e), y = fs::weakly_canonical(b, e);
    return x.empty() || y.empty() ? a.lexically_normal() == b.lexically_normal() : x == y;
}

bool inside(const fs::path& path, const fs::path& folder) {
    std::error_code e;
    fs::path at = away(path) ? fs::path() : fs::weakly_canonical(path, e);
    if (e || at.empty()) at = path.lexically_normal();
    for (;;) {
        if (same(at, folder)) return true;
        const fs::path up = at.parent_path();
        if (up == at || up.empty()) return false;
        at = up;
    }
}

fs::path base_of(Kind kind, const fs::path& chosen) {
    fs::path at = chosen.lexically_normal();
    if (!at.has_filename() && at.has_parent_path() && at.parent_path() != at) at = at.parent_path();
    return kind != Kind::Settings && at.filename() == name(kind) && holds(kind, at) ? at.parent_path() : at;
}

uint64_t size_of(Kind kind, const fs::path& at) {
    std::vector<fs::path> files;
    list(kind, at, files);
    uint64_t all = 0;
    for (const fs::path& f : files) {
        std::error_code e;
        const uint64_t size = fs::file_size(in(at, f), e);
        if (!e) all += size;
    }
    return all;
}

bool writable(const fs::path& folder) {
    if (away(folder)) return false;
    std::error_code e;
    const fs::path probe = folder / ".superpaperflip-test";
    bool ok;
    {
        const File f(probe, O_WRONLY | O_CREAT | O_TRUNC);
        ok = f && f.write("x", 1);
    }
    fs::remove(probe, e);
    return ok;
}

static bool readable(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return in && !in.ignore(std::numeric_limits<std::streamsize>::max()).bad();
}

int64_t changed(Kind kind, const fs::path& at) {
    std::vector<fs::path> files;
    list(kind, at, files);
    int64_t newest = 0;
    for (const fs::path& f : files) {
        struct stat st{};
        if (kind == Kind::Save && !a_save(f)) continue;
        if (stat(in(at, f).string().c_str(), &st)) continue;
        newest = std::max<int64_t>(newest, st.st_mtime);
    }
    return newest;
}

bool make(Kind kind, const fs::path& at) {
    std::error_code e;
    if (kind == Kind::Settings) return fs::is_regular_file(at, e) || write_whole(at, "");
    fs::create_directory(at, e);
    return fs::is_directory(at, e);
}

fs::path unfinished(const fs::path& to) { return plus(to, kCopying); }

void forget_unfinished(const fs::path& to) {
    std::error_code e;
    fs::remove_all(unfinished(to), e);
}

Result copy(Copy& job) {
    const fs::path made = unfinished(job.to);
    forget_unfinished(job.to);
    Result r = fill(job, made);
    std::error_code e;
    if (r == Result::Done) {
        fs::path kept;
        if (!set_aside(job.to, job.aside.empty() ? free_name(job.kind, job.to) : job.aside, kept)) r = Result::NotWritten;
        else {
            fs::rename(made, job.to, e);
            if (e) {
                r = Result::NotWritten;
                if (!kept.empty()) fs::rename(kept, job.to, e);
            } else if (!kept.empty()) {
                if (job.kind != Kind::Settings) move_others(job.kind, kept, job.to);
                if (fs::exists(kept, e)) job.kept = kept.string();
            }
        }
        sync(job.to.parent_path());
    }
    if (r != Result::Done) forget_unfinished(job.to);
    LOG("[folders] copying %s: %s", name(job.kind),
        r == Result::Done ? "copied and checked" : r == Result::Stopped ? "stopped" : r == Result::NoSpace ? "no space" : r == Result::Different ? "the copy is not the same" : "not written");
    return r;
}

Result copy_files(Copy& job, const std::vector<fs::path>& files) {
    const Result r = copy_all(job, job.to, files);
    std::error_code e;
    if (r != Result::Done) fs::remove_all(job.to, e);
    return r;
}

bool remove(Kind kind, const fs::path& at) {
    if (!clear(kind, at)) return false;
    std::error_code e;
#ifdef __ANDROID__
    if (fs::directory_iterator it(at, e), end; !e && it != end && it->path().filename() == ".nomedia" && ++it == end) fs::remove(at / ".nomedia", e);
#endif
    if (kind != Kind::Settings) fs::remove(at, e);  // not with others in it
    return true;
}

bool write_whole(const fs::path& file, const std::string& text) {
    const fs::path part = plus(file, ".new");
    std::error_code e;
    {
        File out(part, O_WRONLY | O_CREAT | O_TRUNC);
        if (!out || !out.write(text.data(), text.size()) || platform::flush(out.fd()) != 0 || !out.close()) {
            out.close();
            fs::remove(part, e);
            return false;
        }
    }
    fs::rename(part, file, e);
    sync(file.parent_path());
    return !e;
}

void sync(const fs::path& path) {
    const File f(path, O_RDONLY);
    if (f) platform::flush(f.fd());
}

void Places::read(const fs::path& file, const fs::path& standard, std::vector<fs::path> closed, bool relative) {
    relative_ = relative;
    file_ = file;
    orders_ = file.parent_path() / kOrders;
    standard_ = standard;
    closed_ = std::move(closed);
    lines_.clear();
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);)
        if (const size_t at = line.find('='); at != line.npos) {
            const std::string key = line.substr(0, at), value = line.substr(at + 1);
            const size_t path = path_of(key, value);
            lines_.emplace_back(key, path == value.size() ? value : value.substr(0, path) + found(value.substr(path)).generic_string());
        }
}

void Places::mend() {
    const std::string left = find(kPart);
    const size_t bar = left.find('|');
    const std::string kind = left.substr(0, bar), made = bar == left.npos ? "" : left.substr(bar + 1);
    if (!left.empty() && !away(made)) {
        std::error_code e;
        Lines now = lines_;
        std::erase_if(now, [](const auto& l) { return l.first == kPart; });
        // what was there goes back when the copy has not taken its place
        const std::string aside = find(kAside);
        if (!aside.empty() && !fs::exists(made, e) && fs::exists(aside, e)) fs::rename(aside, made, e);
        std::erase_if(now, [](const auto& l) { return l.first == kAside; });
        if (!aside.empty() && fs::exists(aside, e)) note_copy(now, kind, aside);
        if (fs::exists(unfinished(made), e)) forget_unfinished(made);
        if (away(made)) return;  // since then: another folder may have been chosen
        if (!fs::exists(unfinished(made), e) && fs::exists(fs::path(made).parent_path(), e)) store(std::move(now));
    }
}

std::vector<fs::path> Places::needed() const {
    std::vector<fs::path> out;
    for (const auto& [key, value] : lines_)
        if (!is_old(key) && key != kPart && key != kAside) out.push_back(value.substr(path_of(key, value)));
    return out;
}

void Places::note_copy(Lines& lines, const std::string& kind, const std::string& at, bool newer) const {
    std::erase_if(lines, [&](const auto& l) { return is_old(l.first) && l.second == kind + "|" + at; });
    lines.emplace_back(newer ? kLeft : kOld, kind + "|" + at);
}

std::string Places::find(const std::string& key) const {
    for (const auto& [name, value] : lines_)
        if (name == key) return value;
    return "";
}

std::string Places::written(const fs::path& path) const {
    const fs::path root = standard_.parent_path();
    if (!relative_ || !inside(path, root)) return path.generic_string();
    std::error_code e;
    return fs::weakly_canonical(path, e).lexically_relative(fs::weakly_canonical(root, e)).generic_string();
}

fs::path Places::found(const std::string& written) const {
    const fs::path path = written;
    return path.is_relative() ? (standard_.parent_path() / path).lexically_normal() : path;
}

bool Places::store(Lines lines) {
    std::string text;
    for (const auto& [name, value] : lines) {
        const size_t path = path_of(name, value);
        text += name + "=" + value.substr(0, path) + (path == value.size() ? "" : written(value.substr(path))) + "\n";
    }
    if (!write_whole(file_, text)) {
        LOG("[folders] the list of them is not written");
        return false;
    }
    lines_ = std::move(lines);
    return true;
}

fs::path Places::at(Kind kind) const {
    const std::string own = find(name(kind));
    return own.empty() ? standard(kind) : fs::path(own);
}

bool Places::of_app(const fs::path& path) const { return inside(path, standard_) || std::any_of(closed_.begin(), closed_.end(), [&](const fs::path& c) { return inside(path, c); }); }

bool Places::custom(Kind kind) const { return !find(name(kind)).empty(); }

bool Places::missing(Kind kind) const {
    std::error_code e;
    if (!custom(kind)) return false;
    const fs::path here = at(kind);
    if (away(here)) return true;
    if (kind == Kind::Settings) return !fs::is_regular_file(here, e) || !readable(here) || !writable(here.parent_path());
    return !fs::is_directory(here, e) || !writable(here);
}

std::vector<Old> Places::old() const {
    std::vector<Old> out;
    for (const auto& [name, value] : lines_)
        for (int k = 0; is_old(name) && k < kKinds; k++) {
            const std::string kind = std::string(kNames[k]) + "|";
            if (!value.starts_with(kind)) continue;
            const fs::path here = value.substr(kind.size());
            std::vector<fs::path> files;
            const bool read = list((Kind)k, here, files);  // the last one is the end of it, also of one that was cut short
            if ((!files.empty() || !read) && !same(here, at((Kind)k))) out.push_back({(Kind)k, here, name == kLeft});
        }
    return out;
}

Fit Places::fit(Kind kind, const fs::path& to) const {
    if (same(to, at(kind))) return Fit::Same;
    for (const fs::path& c : closed_)
        if (inside(to, c)) return Fit::Inside;
    for (const Kind k : {Kind::Save, Kind::States})
        if (inside(to, at(k)) || (k != kind && inside(to, standard(k)))) return Fit::Inside;
    for (int k = 0; k < kKinds && kind != Kind::Settings; k++)
        if (inside(at((Kind)k), to)) return Fit::Inside;
    return writable(to.parent_path()) ? Fit::Good : Fit::NotWritable;
}

void Places::place(Lines& lines, Kind kind, const fs::path& at) const {
    std::erase_if(lines, [&](const auto& l) { return l.first == name(kind) || (is_old(l.first) && l.second == std::string(name(kind)) + "|" + at.generic_string()); });
    if (!same(at, standard(kind))) lines.emplace_back(name(kind), at.generic_string());
}

bool Places::set(Kind kind, const fs::path& at) {
    if (!forget_orders(kind)) return false;
    Lines now = lines_;
    if (const fs::path before = this->at(kind); !same(before, at)) note_copy(now, name(kind), before.generic_string(), newer(changed(kind, before), changed(kind, at)));
    place(now, kind, at);
    return store(std::move(now));
}

std::vector<Old> Places::orders() const {
    std::vector<Old> all;
    std::ifstream in(orders_);
    for (std::string line; std::getline(in, line);)
        for (int k = 0; k < kKinds; k++)
            if (const std::string kind = std::string(kNames[k]) + "|"; line.starts_with(kind) && line.size() > kind.size()) all.push_back({(Kind)k, found(line.substr(kind.size()))});
    return all;
}

bool Places::note_orders(const std::vector<Old>& orders) const {
    std::string text;
    for (const Old& o : orders) text += std::string(name(o.kind)) + "|" + written(o.at) + "\n";
    std::error_code e;
    if (!text.empty()) return std::count(text.begin(), text.end(), '\n') == (ptrdiff_t)orders.size() && write_whole(orders_, text);
    fs::remove(orders_, e);
    sync(orders_.parent_path());
    return !e;
}

bool Places::order(Kind kind, const std::function<bool()>& stopped) {
    before_ = orders();
    std::vector<Old> all = before_;
    all.push_back({kind, at(kind)});
    if (kind == Kind::States)
        for (const Old& o : old())
            if (o.kind == kind && !o.newer) all.push_back(o);
    return !(stopped && stopped()) && note_orders(all);
}

bool Places::order(const Old& old) {
    std::vector<Old> all = orders();
    all.push_back(old);
    return note_orders(all);
}

bool Places::take_back() const { return note_orders(before_); }

bool Places::carry_out() {
    std::vector<Old> now = orders(), wait;
    const auto later = std::stable_partition(now.begin(), now.end(), [](const Old& o) {
        std::error_code e;
        if (away(o.at)) return false;
        return fs::exists(o.at, e) || fs::exists(o.at.parent_path(), e);
    });
    wait.assign(later, now.end()), now.erase(later, now.end());
    // An order that stayed would delete at the next start what the player has saved until then.
    if (!now.empty() && !note_orders(wait)) return false;
    bool ok = true;
    for (const Old& o : now) {
        const std::string line = std::string(name(o.kind)) + "|" + o.at.generic_string();
        if (same(o.at, at(o.kind))) ok &= custom(o.kind) ? clear(o.kind, o.at) : folders::remove(o.kind, o.at);
        else if (std::any_of(lines_.begin(), lines_.end(), [&](const auto& l) { return is_old(l.first) && l.second == line; })) {
            const bool gone = folders::remove(o.kind, o.at);
            if (gone) forget_old(o);
            ok &= gone;
        }
    }
    return ok;
}

void Places::forget_old(const Old& old) {
    Lines now = lines_;
    std::erase_if(now, [&](const auto& l) { return is_old(l.first) && l.second == std::string(name(old.kind)) + "|" + old.at.generic_string(); });
    store(std::move(now));
}

void Places::end_drop(const Old& old, bool gone) {
    if (gone) forget_old(old);
    std::vector<Old> all = orders();
    std::erase_if(all, [&](const Old& o) { return o.kind == old.kind && o.at == old.at; });
    note_orders(all);
}

bool Places::drop_old(const Old& old) {
    order(old);  // without space for it, an end of the program in between leaves some files, and the folder in the list
    const bool gone = folders::remove(old.kind, old.at);
    end_drop(old, gone);
    return gone;
}

// Another folder is chosen: the files that were to be deleted are not those in use any more.
bool Places::forget_orders(Kind kind) const {
    std::vector<Old> all = orders();
    return !std::erase_if(all, [&](const Old& o) { return o.kind == kind; }) || note_orders(all);
}

bool Places::want(const Job& job) {
    const std::string to = job.to.generic_string();
    if (to.find('\n') != to.npos) return false;
    Lines now = lines_;
    std::erase_if(now, [](const auto& l) { return l.first == kJob; });
    now.emplace_back(kJob, std::string(name(job.kind)) + (job.copy ? "|copy|" : "|use|") + to);
    return store(std::move(now));
}

Waits Places::take(Job& job) {
    const std::string s = find(kJob);
    if (s.empty()) return Waits::Nothing;
    const size_t a = s.find('|'), b = s.find('|', a + 1);
    const auto* kind = std::find(std::begin(kNames), std::end(kNames), s.substr(0, a));
    const bool known = b != s.npos && kind != std::end(kNames);
    if (known) job = {(Kind)(kind - kNames), s.substr(a + 1, b - a - 1) == "copy", s.substr(b + 1)};
    Lines now = lines_;
    std::erase_if(now, [](const auto& l) { return l.first == kJob; });
    if (!store(std::move(now))) return known ? Waits::Stuck : Waits::Nothing;
    return known ? Waits::Job : Waits::Nothing;
}

Result Places::run(const Job& job, Copy& copy) {
    if (!job.copy) return !make(job.kind, job.to) ? Result::NotWritten : set(job.kind, job.to) ? Result::Done : Result::NotNoted;
    std::error_code e;
    const fs::path from = at(job.kind);
    const std::string kind = name(job.kind), to = job.to.generic_string();
    Lines now = lines_, during = lines_;
    copy.aside = free_name(job.kind, job.to);
    during.emplace_back(kPart, kind + "|" + to);
    during.emplace_back(kAside, copy.aside.generic_string());
    if (!forget_orders(job.kind) || !store(during)) return Result::NotNoted;
    copy.kind = job.kind;
    copy.from = from;
    copy.to = job.to;
    const Result r = folders::copy(copy);
    if (r != Result::Done) {
        store(std::move(now));
        return r;
    }
    if (holds(job.kind, from)) note_copy(now, kind, from.generic_string());
    if (!copy.kept.empty()) note_copy(now, kind, copy.kept);
    place(now, job.kind, job.to);
    if (store(std::move(now))) return r;
    if (!copy.kept.empty() && job.kind != Kind::Settings) move_others(job.kind, job.to, copy.kept);
    remove(job.kind, job.to);
    if (!copy.kept.empty() && !fs::exists(job.to, e)) fs::rename(copy.kept, job.to, e);
    return Result::NotNoted;
}

}  // namespace folders
