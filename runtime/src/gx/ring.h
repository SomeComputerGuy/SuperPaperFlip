// SPDX-License-Identifier: MPL-2.0
// The command stream on its way from the game thread to the graphics thread.
//
// Positions count the bytes since the start and never go back. The game thread remembers the position after
// a token or "draw done"; once the graphics thread has carried out everything up to it, the game may change
// the vertices, display lists and textures that those commands use.
#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

#include "gx/parser.h"

namespace gx {

class Ring {
public:
    static constexpr size_t kSize = 8u << 20;

    explicit Ring(size_t size = kSize);  // a power of two
    Ring(const Ring&) = delete;
    Ring& operator=(const Ring&) = delete;

    // ---- game thread ----
    // Appends to the stream; waits while the ring is full. After stop() the bytes are dropped.
    void write(const void* data, size_t size);
    void write8(uint8_t v) { write(&v, 1); }
    void write16(uint16_t v) { write_number(v); }
    void write32(uint32_t v) { write_number(v); }
    void write64(uint64_t v) { write_number(v); }
    // Bytes reach the graphics thread in blocks. This sends the rest and returns the position after it.
    // Call it before the game thread waits for anything, and at least once per frame.
    uint64_t position();
    // The stream is complete; the graphics thread ends when it has read it all.
    void finish();

    // ---- any thread ----
    enum class Wait {
        Done,
        Unfinished,  // everything was read, but the last command is not complete
        Stopped,     // see error()
    };
    // Waits until the graphics thread has carried out the stream up to this position, as returned by position().
    Wait wait(uint64_t position);
    bool reached(uint64_t position) const { return done_.load(std::memory_order_acquire) >= position; }
    // wait() would not wait any more
    bool passed(uint64_t position) const { return reached(position) || read_.load(std::memory_order_acquire) >= position || stopped(); }
    // Ends everything now: no thread waits here any more. The first reason given stays.
    void stop(const std::string& why);
    bool stopped() const { return stopped_.load(std::memory_order_acquire); }
    std::string error() const;
    // The graphics thread is to call Work::before() soon, also if no more bytes come.
    void call();
    // While the two threads answer each other many times per frame: how long to look for news before sleeping.
    void set_spin(uint32_t microseconds) { spin_.store(microseconds, std::memory_order_relaxed); }

    // ---- graphics thread ----
    // What else that thread does between the pieces of the stream.
    class Work {
    public:
        virtual ~Work() = default;
        virtual void before() = 0;  // the bytes of a piece are there and none of them is read yet; also after call()
        virtual void after() = 0;   // a piece is carried out, and who waited for that goes on
    };
    // Feeds the parser until the stream is finished (true) or stopped (false: a bad stream, or stop()).
    // Once per ring, with a parser that has read nothing yet: both count the same positions.
    bool run(Parser& parser, Work* work = nullptr);

private:
    static constexpr size_t kBlock = 1024;       // bytes the game thread collects
    static constexpr size_t kPiece = 64u << 10;  // bytes the graphics thread takes at a time

    template <class T>
    void write_number(T v) {
        uint8_t b[sizeof v];
        for (size_t i = 0; i < sizeof v; ++i) b[i] = uint8_t(v >> 8 * (sizeof v - 1 - i));
        write(b, sizeof b);
    }
    void copy_in(const uint8_t* data, size_t size);
    void send();
    template <class Ready>
    void sleep_until(std::condition_variable& cv, std::atomic<uint32_t>& sleepers, Ready ready);
    void wake(std::condition_variable& cv, std::atomic<uint32_t>& sleepers);

    const size_t size_;
    const std::unique_ptr<uint8_t[]> bytes_;

    // game thread only
    alignas(64) uint64_t written_ = 0;
    uint64_t free_until_ = 0;  // last known: read_ + size_

    alignas(64) std::atomic<uint64_t> sent_{0};  // by the game thread: written and visible
    alignas(64) std::atomic<uint64_t> read_{0};  // by the graphics thread: the ring no longer needs these bytes
    std::atomic<uint64_t> done_{0};              // by the graphics thread: carried out; set before read_

    alignas(64) std::atomic<bool> finished_{false}, stopped_{false}, called_{false};
    std::atomic<uint32_t> spin_{0};
    // Sleeping: a sleeper counts itself and then looks once more, a waker changes the value and then looks for
    // sleepers. Both in the one order of seq_cst, so one of them sees the other.
    std::atomic<uint32_t> data_sleepers_{0}, progress_sleepers_{0};
    mutable std::mutex mutex_;
    std::condition_variable data_, progress_;
    std::string error_;
};

inline void Ring::write(const void* data, size_t size) {
    if (written_ + size <= free_until_ && (written_ & (size_ - 1)) + size <= size_) {
        std::memcpy(bytes_.get() + (written_ & (size_ - 1)), data, size);
        written_ += size;
        if (written_ - sent_.load(std::memory_order_relaxed) >= kBlock) send();
        return;
    }
    copy_in(static_cast<const uint8_t*>(data), size);
}

}  // namespace gx
