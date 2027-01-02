// SPDX-License-Identifier: MPL-2.0
#include "disc_reader.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "../platform.h"
#include "../runtime.h"

namespace console::disc_reader {

std::chrono::milliseconds g_longest{15000};  // a hard disk that sleeps needs up to about ten seconds
void (*g_on_lost)() = nullptr;
std::chrono::steady_clock::time_point (*g_until)() = nullptr;

namespace {

struct Read {
    uint64_t at;
    std::vector<uint8_t> data;
    bool done = false;
    std::chrono::steady_clock::time_point lost_at{};  // if it is not done by then; set when it is first to be taken
};
disc::Partition* g_disc = nullptr;
std::mutex g_mutex;
std::condition_variable g_asked, g_done;
std::deque<std::shared_ptr<Read>> g_reads;  // in the order they were asked for, until they are taken
int g_reading = 0;                          // so many threads use the disc
int g_thread = 0;                           // the one that reads; those before it hang in a read, and end when it does
std::atomic<bool> g_lost{false};            // changes with g_mutex

void work(int self) {
    platform::set_thread_name("disc");
    std::unique_lock<std::mutex> lock(g_mutex);
    for (;;) {
        if (self != g_thread) return g_asked.notify_one();  // another one reads by now: this call was for it
        std::shared_ptr<Read> next;
        if (!g_lost) for (const auto& r : g_reads) if (!r->done) { next = r; break; }
        if (!next) {
            g_asked.wait(lock);
            continue;
        }
        g_reading++;
        disc::Partition* disc = g_disc;
        std::vector<uint8_t> data(next->data.size());
        lock.unlock();
        const bool good = disc->read(next->at, (uint32_t)data.size(), data.data());
        if (!good) LOG("[disc] cannot read %zu bytes at %llX", data.size(), (unsigned long long)next->at);
        lock.lock();
        g_reading--;
        if (good && !next->done) next->data = std::move(data), next->done = true;
        if (self != g_thread) {
            g_done.notify_all();
            return;
        }
        // what nobody waits for any more is no reason to stop the game
        const bool lost = !good && std::ranges::find(g_reads, next) != g_reads.end();
        if (lost) g_lost = true;
        g_done.notify_all();
        if (!lost || !g_on_lost) continue;
        lock.unlock();
        g_on_lost();
        lock.lock();
    }
}

}  // namespace

void start(disc::Partition* disc) {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_reads.clear();
    g_done.wait(lock, [] { return !g_reading; });
    g_disc = disc;
    g_lost = false;
    if (!g_thread) std::thread(work, ++g_thread).detach();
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
    // not always the first: an answer that was put off can come after those of later reads
    const auto it = std::ranges::find_if(g_reads, [&](const auto& r) { return r->at == at && r->data.size() == size; });
    if (it == g_reads.end()) fatal("nobody asked for the disc at %llX", (unsigned long long)at);
    const std::shared_ptr<Read> read = *it;
    if (read->lost_at == std::chrono::steady_clock::time_point{}) read->lost_at = std::chrono::steady_clock::now() + g_longest;
    const auto until = g_until ? std::min(g_until(), read->lost_at) : read->lost_at;
    if (!g_done.wait_until(lock, until, [&] { return read->done || g_lost; })) {
        if (std::chrono::steady_clock::now() < read->lost_at) return false;
        LOG("[disc] no answer for %zu bytes at %llX", read->data.size(), (unsigned long long)at);
        g_lost = true;
        lock.unlock();
        if (g_on_lost) g_on_lost();
        return false;
    }
    if (!read->done) return false;
    std::erase(g_reads, read);
    memcpy(to, read->data.data(), size);
    return true;
}

bool lost() { return g_lost; }

bool can_read(disc::Partition& fresh) {
    std::unique_lock<std::mutex> lock(g_mutex);
    const auto it = std::ranges::find_if(g_reads, [](const auto& r) { return !r->done; });
    if (it == g_reads.end()) return true;
    const uint64_t at = (*it)->at;
    std::vector<uint8_t> data((*it)->data.size());
    lock.unlock();
    return fresh.read(at, (uint32_t)data.size(), data.data());
}

void again() {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_lost = false;
    for (const auto& r : g_reads) r->lost_at = {};
    if (g_reading) std::thread(work, ++g_thread).detach();  // the one before may hang for good
    g_asked.notify_one();
}

}  // namespace console::disc_reader
