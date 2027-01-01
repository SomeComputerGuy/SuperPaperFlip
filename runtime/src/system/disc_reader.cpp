// SPDX-License-Identifier: MPL-2.0
#include "disc_reader.h"

#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "../platform.h"

namespace console::disc_reader {
namespace {

struct Read {
    uint64_t at;
    std::vector<uint8_t> data;
    bool done = false, good = false;
};
disc::Partition* g_disc = nullptr;
std::mutex g_mutex;
std::condition_variable g_asked, g_done;
std::deque<std::shared_ptr<Read>> g_reads;  // in the order they were asked for, until they are taken
bool g_reading = false;                     // the thread uses the disc

void work() {
    platform::set_thread_name("disc");
    std::unique_lock<std::mutex> lock(g_mutex);
    for (;;) {
        std::shared_ptr<Read> next;
        for (const auto& r : g_reads) if (!r->done) { next = r; break; }
        if (!next) {
            g_asked.wait(lock);
            continue;
        }
        g_reading = true;
        disc::Partition* disc = g_disc;
        lock.unlock();
        const bool good = disc->read(next->at, (uint32_t)next->data.size(), next->data.data());
        lock.lock();
        next->done = true, next->good = good;
        g_reading = false;
        g_done.notify_all();
    }
}

}  // namespace

void start(disc::Partition* disc) {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_reads.clear();
    g_done.wait(lock, [] { return !g_reading; });
    g_disc = disc;
    static const bool started = [] { return std::thread(work).detach(), true; }();
    (void)started;
}

void forget() {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_reads.clear();  // the one that is being read keeps its place until it is done (work)
}

void ask(uint64_t at, uint32_t size) {
    auto read = std::make_shared<Read>();
    read->at = at, read->data.resize(size);
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_reads.push_back(std::move(read));
    g_asked.notify_one();
}

bool take(uint64_t at, uint32_t size, uint8_t* to) {
    std::unique_lock<std::mutex> lock(g_mutex);
    if (g_reads.empty() || g_reads.front()->at != at || g_reads.front()->data.size() != size) return false;
    const std::shared_ptr<Read> read = g_reads.front();
    g_done.wait(lock, [&] { return read->done; });
    g_reads.pop_front();
    if (read->good) memcpy(to, read->data.data(), size);
    return read->good;
}

}  // namespace console::disc_reader
