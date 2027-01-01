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

namespace {

struct Read {
    uint64_t at;
    std::vector<uint8_t> data;
    bool done = false;
};
constexpr std::chrono::milliseconds kPauses[] = {std::chrono::milliseconds(50), std::chrono::milliseconds(200), std::chrono::milliseconds(500)};  // before a read is tried again
disc::Partition* g_disc = nullptr;
std::mutex g_mutex;
std::condition_variable g_asked, g_done;
std::deque<std::shared_ptr<Read>> g_reads;  // in the order they were asked for, until they are taken
bool g_reading = false;                     // the thread uses the disc
std::atomic<bool> g_lost{false};            // changes with g_mutex

bool read(disc::Partition& disc, Read& r) {
    if (disc.read(r.at, (uint32_t)r.data.size(), r.data.data())) return true;
    for (const auto pause : kPauses) {
        std::this_thread::sleep_for(pause);
        if (!disc.read(r.at, (uint32_t)r.data.size(), r.data.data())) continue;
        LOG("[disc] %zu bytes at %llX could only be read at another try", r.data.size(), (unsigned long long)r.at);
        return true;
    }
    LOG("[disc] cannot read %zu bytes at %llX", r.data.size(), (unsigned long long)r.at);
    return false;
}

void work() {
    platform::set_thread_name("disc");
    std::unique_lock<std::mutex> lock(g_mutex);
    for (;;) {
        std::shared_ptr<Read> next;
        if (!g_lost) for (const auto& r : g_reads) if (!r->done) { next = r; break; }
        if (!next) {
            g_asked.wait(lock);
            continue;
        }
        g_reading = true;
        disc::Partition* disc = g_disc;
        lock.unlock();
        const bool good = read(*disc, *next);
        lock.lock();
        next->done = good;
        // what nobody waits for any more is no reason to stop the game
        const bool lost = !good && std::ranges::find(g_reads, next) != g_reads.end();
        if (lost) g_lost = true;
        g_reading = false;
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
    // not always the first: an answer that was put off can come after those of later reads
    const auto it = std::ranges::find_if(g_reads, [&](const auto& r) { return r->at == at && r->data.size() == size; });
    if (it == g_reads.end()) fatal("nobody asked for the disc at %llX", (unsigned long long)at);
    const std::shared_ptr<Read> read = *it;
    if (!g_done.wait_for(lock, g_longest, [&] { return read->done || g_lost; })) {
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
    g_asked.notify_one();
}

}  // namespace console::disc_reader
