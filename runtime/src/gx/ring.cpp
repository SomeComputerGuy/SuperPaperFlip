// SPDX-License-Identifier: MPL-2.0
#include "gx/ring.h"

#include <bit>
#include <chrono>
#include <stdexcept>

namespace gx {
namespace {
void relax() {
#if defined(__aarch64__)
    __asm__ volatile("isb");
#elif defined(__x86_64__)
    __builtin_ia32_pause();
#endif
}
}  // namespace

Ring::Ring(size_t size) : size_(size), bytes_(new uint8_t[size]), free_until_(size) {
    if (!std::has_single_bit(size)) throw std::invalid_argument("gx::Ring: size is not a power of two");
}

template <class Ready>
void Ring::sleep_until(std::condition_variable& cv, std::atomic<uint32_t>& sleepers, Ready ready) {
    if (ready()) return;
    if (const uint32_t us = spin_.load(std::memory_order_relaxed)) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
        do {
            for (int i = 0; i < 16; ++i) {
                if (ready()) return;
                relax();
            }
        } while (std::chrono::steady_clock::now() < end);
    }
    std::unique_lock<std::mutex> lk(mutex_);
    sleepers.fetch_add(1);
    cv.wait(lk, ready);
    sleepers.fetch_sub(1);
}

void Ring::wake(std::condition_variable& cv, std::atomic<uint32_t>& sleepers) {
    if (!sleepers.load()) return;
    { std::lock_guard<std::mutex> lk(mutex_); }  // the sleeper is past its last look
    cv.notify_all();
}

void Ring::send() {
    sent_.store(written_);
    wake(data_, data_sleepers_);
}

uint64_t Ring::position() {
    if (sent_.load(std::memory_order_relaxed) != written_) send();
    return written_;
}

void Ring::finish() {
    position();
    finished_.store(true);
    wake(data_, data_sleepers_);
}

void Ring::copy_in(const uint8_t* data, size_t size) {
    while (size) {
        if (written_ == free_until_) {
            free_until_ = read_.load() + size_;
            if (written_ == free_until_) {
                position();
                sleep_until(progress_, progress_sleepers_, [&] { return stopped_.load() || read_.load() + size_ != written_; });
                if (stopped_.load()) return;
                continue;
            }
        }
        const size_t at = written_ & (size_ - 1);
        const size_t n = std::min({size, size_ - at, size_t(free_until_ - written_)});
        std::memcpy(bytes_.get() + at, data, n);
        data += n;
        size -= n;
        written_ += n;
        if (written_ - sent_.load(std::memory_order_relaxed) >= kBlock) send();
    }
}

Ring::Wait Ring::wait(uint64_t position) {
    sleep_until(progress_, progress_sleepers_, [&] { return stopped_.load() || done_.load() >= position || read_.load() >= position; });
    // done_ is set before read_: if it is still behind now, the bytes were read without completing a command
    if (done_.load() >= position) return Wait::Done;
    return stopped_.load() ? Wait::Stopped : Wait::Unfinished;
}

void Ring::call() {
    called_.store(true);
    wake(data_, data_sleepers_);
}

void Ring::stop(const std::string& why) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (stopped_.load()) return;
        error_ = why;
        stopped_.store(true);
    }
    data_.notify_all();
    progress_.notify_all();
}

std::string Ring::error() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return error_;
}

bool Ring::run(Parser& parser, Work* work) {
    uint64_t at = 0;
    for (;;) {
        sleep_until(data_, data_sleepers_, [&] { return stopped_.load() || sent_.load() != at || finished_.load() || called_.load(); });
        if (stopped_.load()) return false;
        const uint64_t end = sent_.load();
        // after the look at the bytes: what was said before they were sent is known then
        const bool called = called_.exchange(false);
        if (work && (called || end != at)) work->before();
        if (end == at) {
            if (!finished_.load() || sent_.load() != at) continue;
            // finished: that was set after the last bytes were sent
            if (!parser.unfinished()) return true;
            stop("graphics commands: the stream ends inside a command (byte " + std::to_string(parser.position()) + ")");
            return false;
        }
        const size_t from = at & (size_ - 1);
        const size_t n = std::min({size_t(end - at), size_ - from, kPiece});
        const bool good = parser.feed(bytes_.get() + from, n);
        at += n;
        done_.store(parser.position());
        if (!good) {
            stop(parser.error());
            return false;
        }
        read_.store(at);
        wake(progress_, progress_sleepers_);
        if (work) work->after();
    }
}

}  // namespace gx
