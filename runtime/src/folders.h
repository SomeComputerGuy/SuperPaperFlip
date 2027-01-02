// Folders of the player's own for the save files, the save states and the settings: on a card, another drive, or one that a
// sync program keeps. A copy is compared with what it was made of before it is used, and the old one stays.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace folders {

enum class Kind { Save, States, Settings };
constexpr int kKinds = 3;

// A drive that does not answer now: what is on it counts as not there, instead of being waited for
extern bool (*g_away)(const std::filesystem::path& path);

const char* name(Kind kind);
bool belongs(Kind kind, const std::filesystem::path& file);
bool holds(Kind kind, const std::filesystem::path& at);

bool same(const std::filesystem::path& a, const std::filesystem::path& b);
bool inside(const std::filesystem::path& path, const std::filesystem::path& folder);
bool writable(const std::filesystem::path& folder);
std::filesystem::path base_of(Kind kind, const std::filesystem::path& chosen);

uint64_t size_of(Kind kind, const std::filesystem::path& at);

constexpr uint64_t kSpare = 32ull << 20;  // stays free besides a copy
enum class Result { Done, Stopped, NoSpace, NotWritten, Different, NotNoted };  // the last one: the app's own list could not be written
struct Copy {
    Kind kind;
    std::filesystem::path from, to;
    std::function<bool(uint64_t done, uint64_t total)> progress;
    std::string kept;  // where what was there before is now
    std::filesystem::path aside;  // the name for that, empty: a new one
    uint64_t need = 0, free = 0;
};
Result copy(Copy& job);
Result copy_files(Copy& job, const std::vector<std::filesystem::path>& files);  // those of `from`, whatever they are, to the new folder `to`; checked as well
int64_t changed(Kind kind, const std::filesystem::path& at);  // seconds since 1970
constexpr bool newer(int64_t a, int64_t b) { return a > b + 2; }
bool make(Kind kind, const std::filesystem::path& at);
std::filesystem::path unfinished(const std::filesystem::path& to);
void forget_unfinished(const std::filesystem::path& to);

bool remove(Kind kind, const std::filesystem::path& at);  // only what is the app's. false: some of it is still there

bool write_whole(const std::filesystem::path& file, const std::string& text);
void sync(const std::filesystem::path& path);

struct Job {
    Kind kind = Kind::Save;
    bool copy = false;
    std::filesystem::path to;
};

struct Old {
    Kind kind;
    std::filesystem::path at;
    bool newer = false;
};

enum class Waits { Nothing, Job, Stuck };  // Stuck: the list cannot be written, so it is not done
enum class Fit { Good, Same, Inside, NotWritable };

class Places {
public:
    void load(const std::filesystem::path& file, const std::filesystem::path& standard, std::vector<std::filesystem::path> closed, bool relative = false) {
        read(file, standard, std::move(closed), relative);
        mend();
    }
    void read(const std::filesystem::path& file, const std::filesystem::path& standard, std::vector<std::filesystem::path> closed, bool relative);  // touches none of the folders
    void mend();                                       // ends what was cut off in them
    std::vector<std::filesystem::path> needed() const;  // the player's own folders in use, and those of a job
    std::string written(const std::filesystem::path& path) const;
    std::filesystem::path found(const std::string& written) const;

    std::filesystem::path at(Kind kind) const;
    std::filesystem::path in(Kind kind, const std::filesystem::path& base) const { return base / name(kind); }
    std::filesystem::path standard(Kind kind) const { return standard_ / name(kind); }
    bool of_app(const std::filesystem::path& path) const;  // in one of the app's own folders: it can go with the app
    bool custom(Kind kind) const;
    bool missing(Kind kind) const;
    std::vector<Old> old() const;

    Fit fit(Kind kind, const std::filesystem::path& to) const;
    bool set(Kind kind, const std::filesystem::path& at);
    // Deleting. Each order names its folder and is for that one only; they are kept beside the list of folders, on this device.
    bool drop_old(const Old& old);              // at once; the next start ends one that was cut short
    bool order(const Old& old);                 // the same in parts: before folders::remove(),
    void end_drop(const Old& old, bool gone);   // and after it
    // `stopped`: asked once the folders are read, and then nothing is noted
    bool order(Kind kind, const std::function<bool()>& stopped = nullptr);  // at the next start: the files in use, and the older save states that are kept
    bool take_back() const;
    bool carry_out();                           // at the start

    bool want(const Job& job);
    Waits take(Job& job);
    Result run(const Job& job, Copy& copy);

private:
    using Lines = std::vector<std::pair<std::string, std::string>>;
    std::string find(const std::string& key) const;
    bool store(Lines lines);
    void note_copy(Lines& lines, const std::string& kind, const std::string& at, bool newer = false) const;
    void place(Lines& lines, Kind kind, const std::filesystem::path& at) const;
    std::vector<Old> orders() const;
    bool note_orders(const std::vector<Old>& orders) const;
    bool forget_orders(Kind kind) const;
    void forget_old(const Old& old);

    std::filesystem::path file_, orders_, standard_;
    std::vector<std::filesystem::path> closed_;
    Lines lines_;
    std::vector<Old> before_;
    bool relative_ = false;
};

}  // namespace folders
