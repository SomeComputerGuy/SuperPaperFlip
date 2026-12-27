// The drawings of the game's figures, kTimes as large, made on this device from the player's disc and kept in one file.
#pragma once
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "packed.h"
#include "pixels.h"

namespace redraw {

constexpr uint32_t kVersion = 2;  // another one when the drawings are made in another way
constexpr uint32_t kLevels = 3;  // of each drawing; the last one is as large as the original

// The file: a head, then for each drawing its own head and its levels, without_empty(). It only grows, so what was made before
// the app was closed stays.
class Figures {
public:
    struct Entry {
        uint64_t at;  // in the file
        uint32_t size;  // there
        uint32_t w, h;  // of the original
    };
    ~Figures();
    // To read them; null: there is no file, or another version of the app made it.
    static std::shared_ptr<Figures> open(const std::string& path);
    // To add to them; makes the file. null: that fails.
    static std::shared_ptr<Figures> make(const std::string& path, Packing packing);

    Packing packing() const { return packing_; }
    // by gx::TextureName::texture; null: there is none
    const Entry* find(uint64_t texture) const;
    size_t count() const { return entries_.size(); }
    std::vector<uint8_t> read(const Entry& e) const;  // empty: that fails
    bool add(uint64_t texture, uint32_t w, uint32_t h, const std::vector<uint8_t>& levels);

private:
    bool take_over(uint64_t size);
    mutable std::mutex mutex_;
    FILE* file_ = nullptr;
    uint64_t end_ = 0;
    Packing packing_{};
    std::map<uint64_t, Entry> entries_;
};

// Reads drawings one after the other in a thread of its own.
class Reader {
public:
    explicit Reader(std::shared_ptr<const Figures> figures);
    ~Reader();  // those that wait are not read any more
    std::future<std::vector<uint8_t>> read(const Figures::Entry& e);

private:
    void work();
    struct Order {
        Figures::Entry entry;
        std::promise<std::vector<uint8_t>> done;
    };
    std::shared_ptr<const Figures> figures_;
    std::mutex mutex_;
    std::condition_variable filled_;
    std::deque<Order> orders_;
    bool ends_ = false;
    std::thread thread_;
};

FILE* open_file(const std::string& path, const char* how);  // a path in UTF-8, on Windows, too

}  // namespace redraw
