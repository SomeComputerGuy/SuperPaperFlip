// The game's pictures (of its pictures, levels, windows), redrawn kTimes as large on this device from the player's disc and kept in
// one file.
#pragma once
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "packed.h"
#include "pixels.h"

namespace redraw {

constexpr uint32_t kVersion = 7;  // of the file. When pictures are drawn in another way, only those are drawn again: see changed.h
constexpr uint32_t kLevels = 3;  // of each drawing; the last one is as large as the original. Smaller ones that the disc has follow as they are

// The picture that is redrawn and shown for this one. On every disc the starry sky of 19 rooms of chapters 4-1 to 4-3 is put
// together wrongly, with a break through its middle; the first room of 4-1 has the same sky whole.
constexpr uint64_t shown_for(uint64_t texture) { return texture == 0x05B2D0F39E9DB43E ? 0x1D881E5F97CA2DF1 : texture; }

// The file: a head, then one record after the other, a picture or a note about the work. It only grows, so what was made before the
// app was closed stays; a picture that is drawn again counts instead of the one before, see tidy(). Beside it lies a list of the
// records, so that a start does not have to look at each: it is written now and then, only what was added after it is looked at.
class Pictures {
public:
    struct Entry {
        uint64_t at;  // in the file
        uint32_t size;  // there
        uint32_t w, h;  // of the original
        uint32_t smaller;  // so many levels after the first kLevels
        uint32_t rules;  // it was drawn by those, see changed.h
    };
    ~Pictures();
    // To read them; null: there is no file, or another version of the app made it.
    static std::shared_ptr<Pictures> open(const std::string& path);
    // To add to them; makes the file. Those of another packing go; nullopt: any will do. null: that fails.
    static std::shared_ptr<Pictures> make(const std::string& path, std::optional<Packing> packing);

    static void remove(const std::string& path);
    // Writes the file again without what doesn't count any more, while nobody has it open. false: it stays as it is.
    static bool tidy(const std::string& path, const std::function<bool()>& cancel);
    // the bytes of a file that open() doesn't take, as another version made it: make() replaces it
    static uint64_t outdated(const std::string& path);

    Packing packing() const { return packing_; }
    // by gx::TextureName::texture
    std::optional<Entry> find(uint64_t texture) const;
    size_t count() const { return entries_.size(); }
    uint64_t dead() const;  // bytes of records that don't count any more
    uint64_t size() const { return end_; }
    std::vector<uint64_t> textures() const;
    std::vector<uint8_t> read(const Entry& e) const;  // empty: that fails

    bool add(uint64_t texture, uint32_t w, uint32_t h, const std::vector<uint8_t>& levels, uint32_t smaller = 0, uint32_t rules = 0);
    // A picture is begun before it is drawn. If it is neither added nor given back, the app died meanwhile, maybe of it.
    bool begin(uint64_t texture);
    bool give_back(uint64_t texture);
    int deaths(uint64_t texture) const;
    // all that can be redrawn of this version of the game is; the versions share the file, as most of theirs are the same
    bool finish(const std::string& version);
    bool finished(const std::string& version) const;
    // It did not work with this, such as a graphics chip with its driver. After the second time, or if it is certain, it is not tried again.
    bool failed(const std::string& with, bool certain = false);
    bool gave_up(const std::string& with) const;
    bool gave_up() const { return !unable_.empty(); }
    // The same as begin(), give_back() and deaths() for what may end the app before any picture is there, such as that driver.
    bool trying(const std::string& with);
    void tried(const std::string& with);
    int ended_by(const std::string& with) const;
    bool try_again();  // forgets all failures, but not what the app died of

private:
    enum class Record : uint32_t;
    bool take_over(uint64_t size);
    void take_list(uint64_t size);
    void write_list();
    bool write(Record kind, uint64_t name, uint32_t w = 0, uint32_t h = 0, const std::vector<uint8_t>& stored = {}, uint32_t smaller = 0, uint32_t rules = 0);
    void note(Record kind, uint64_t name);
    mutable std::mutex mutex_;
    FILE* file_ = nullptr;
    std::string path_;
    uint64_t end_ = 0, last_ = 0;  // of the last record, where it begins
    int unlisted_ = 0;  // so many records the list does not have; only counted when the file is written
    bool writes_ = false;
    Packing packing_{};
    std::map<uint64_t, Entry> entries_;
    std::map<uint64_t, int> begun_;
    std::set<uint64_t> finished_;
    std::map<uint64_t, int> unable_;
};

// Reads drawings one after the other in a thread of its own.
class Reader {
public:
    explicit Reader(std::shared_ptr<const Pictures> pictures);
    ~Reader();  // those that wait are not read any more
    std::future<std::vector<uint8_t>> read(const Pictures::Entry& e);

private:
    void work();
    struct Order {
        Pictures::Entry entry;
        std::promise<std::vector<uint8_t>> done;
    };
    std::shared_ptr<const Pictures> pictures_;
    std::mutex mutex_;
    std::condition_variable filled_;
    std::deque<Order> orders_;
    bool ends_ = false;
    std::thread thread_;
};

// a path in UTF-8, on Windows, too
std::filesystem::path path_of(const std::string& path);
FILE* open_file(const std::string& path, const char* how);

}  // namespace redraw
