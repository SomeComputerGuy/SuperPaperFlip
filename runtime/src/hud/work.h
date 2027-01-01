// SPDX-License-Identifier: MPL-2.0
// A thread that draws for the second screen.
#pragma once
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "../art/picture.h"
#include "../platform.h"
#include "raster.h"

namespace hud {

inline ImagePtr image_of(const art::Picture& p) {
    std::vector<uint8_t> out(p.pixels.size() * 4);
    std::memcpy(out.data(), p.pixels.data(), out.size());
    return p.pixels.empty() ? nullptr : Image::straight(p.w, p.h, std::move(out));
}

class Work {
public:
    explicit Work(const char* name) : name_(name), thread_([this] { loop(); }) {}
    ~Work() {
        {
            const std::lock_guard lock(mutex_);
            closed_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    // `job` runs on this thread and says what the app's thread has to do with it.
    void run(std::function<std::function<void()>()> job) {
        {
            const std::lock_guard lock(mutex_);
            jobs_.push_back(std::move(job));
        }
        wake_.notify_all();
    }
    void take() {
        for (;;) {
            std::function<void()> next;
            {
                const std::lock_guard lock(mutex_);
                if (done_.empty()) return;
                next = std::move(done_.front());
                done_.pop_front();
            }
            next();
        }
    }
    void finish() {
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [this] { return jobs_.empty() && !busy_; });
    }

private:
    void loop() {
        platform::set_thread_name(name_);
        platform::set_background_priority(platform::thread_id(), true);
        std::unique_lock lock(mutex_);
        for (;;) {
            wake_.wait(lock, [this] { return closed_ || !jobs_.empty(); });
            if (closed_) return;
            const auto job = std::move(jobs_.front());
            jobs_.pop_front();
            busy_ = true;
            lock.unlock();
            auto then = job();
            lock.lock();
            busy_ = false;
            done_.push_back(std::move(then));
            wake_.notify_all();
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<std::function<void()>()>> jobs_;
    std::deque<std::function<void()>> done_;
    bool closed_ = false, busy_ = false;
    const char* const name_;
    std::thread thread_;
};

}  // namespace hud
