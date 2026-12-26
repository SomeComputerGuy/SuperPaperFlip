// Guest memory, logging and the end of the process.
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "platform.h"
#include "runtime.h"
#include "log_queue.h"
#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace config {
std::string game_dir = "game";
std::string save_dir = "save";
std::string cache_dir;
std::string code_dir;
}  // namespace config

static std::mutex g_log_mutex;
static constexpr int kLogRing = 200, kLogLine = 240;
static char g_log_ring[kLogRing][kLogLine];
static std::atomic<uint32_t> g_log_next{0};
static void ring_put(const char* s, size_t n) {
    char* line = g_log_ring[g_log_next.load() % kLogRing];
    const size_t k = std::min(n, (size_t)kLogLine - 1);
    memcpy(line, s, k);
    line[k] = 0;
    g_log_next++;
}
static void log_write_records(const std::string& rec) {
    platform::LowPriority low;
    logq::Queue::each(rec, [](const char* s, size_t n) {
        if (n == strlen(s)) platform::log_line(s);
        else platform::log_line(std::string(s, n).c_str());
    });
}
static bool log_sync() {
    static const bool on = [] {
        const char* e = getenv("SUPERPAPERFLIP_LOG_SYNC");
        return e && *e && strcmp(e, "0") != 0;
    }();
    return on;
}
static logq::Queue& log_queue() {
    static auto* q = [] {
        auto* made = new logq::Queue(log_write_records);
        atexit([] { log_flush(); });
        return made;
    }();
    return *q;
}
void log_msg(const char* fmt, ...) {
    char buf[4096];
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    const int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    const char* full = buf;
    std::string big;
    if (n >= (int)sizeof buf) {
        big.resize((size_t)n);
        vsnprintf(big.data(), (size_t)n + 1, fmt, ap2);
        full = big.data();
    }
    va_end(ap2);
    const size_t len = n > 0 ? (size_t)n : 0;
    if (log_sync()) {
        std::lock_guard<std::mutex> lk(g_log_mutex);
        ring_put(full, len);
        std::string rec;
        logq::Queue::append(rec, full, len);
        log_write_records(rec);
        return;
    }
    log_queue().push(full, len, [&] { ring_put(full, len); });
}
bool log_flush() {
    if (log_sync()) return true;
    return log_queue().flush();
}

void (*g_before_end)() = nullptr;

void end_process(int status) {
    static std::atomic<bool> ending{false};
    if (ending.exchange(true))
        for (;;) std::this_thread::sleep_for(std::chrono::hours(1));
    if (g_before_end) g_before_end();
    log_flush();
    _exit(status);
}
void log_crash_flush() {
    if (log_sync()) return;
    std::string rec;
    if (!log_queue().try_take(rec) || rec.empty()) return;
    logq::Queue::each(rec, [&](const char* s, size_t n) {
#ifdef __ANDROID__
        __android_log_write(ANDROID_LOG_INFO, "superpaperflip", s);
#else
        if (write(2, s, n) < 0 || write(2, "\n", 1) < 0) {}
#endif
    });
}
void log_ring_write(int fd, void (*out)(int, const char*, size_t)) {
    uint32_t n = g_log_next.load();
    uint32_t first = n > (uint32_t)kLogRing ? n - kLogRing : 0;
    for (uint32_t i = first; i < n; i++) {
        const char* l = g_log_ring[i % kLogRing];
        out(fd, l, strnlen(l, kLogLine));
        out(fd, "\n", 1);
    }
}
[[noreturn]] void fatal(const char* fmt, ...) {
    char buf[4096];
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    const int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    std::string big;
    const char* message = buf;
    if (n >= (int)sizeof buf) {
        big.resize((size_t)n);
        vsnprintf(big.data(), (size_t)n + 1, fmt, ap2);
        message = big.data();
    }
    va_end(ap2);
    exception_report::record(message);
    LOG("FATAL: %s", message);
    log_flush();
    abort();
}

// ---------------------------------------------------------------- memory
namespace mem {
void init() {
    if (!platform::map_fixed(PPC_MEM_BASE, 0x100000000ull)) fatal("cannot reserve guest address space at %p", PPC_MEM_BASE);
    // null page guard: catches guest null-pointer accesses
    platform::no_access(PPC_MEM_BASE, 0x10000);
    // guard ranges around the window: an access that runs past either end faults
    for (uint8_t* g : {PPC_MEM_BASE - 0x10000, PPC_MEM_BASE + 0x100000000ull}) {
        if (!platform::guard(g, 0x10000))
            LOG("[mem] no guard range at %p (taken): an access wrapping past the guest window isn't caught", g);
    }
}
}  // namespace mem

// a function the program imports that no layer provides (recomp/loader.cpp)
extern "C" void hle_unimplemented(Cpu* c, const char* lib, const char* name) {
    static std::mutex m;
    static std::unordered_map<std::string, int> seen;
    {
        std::lock_guard<std::mutex> lk(m);
        int& n = seen[std::string(lib) + "." + name];
        if (n++ < 3)
            log_msg("[hle] unimplemented %s.%s(%08X, %08X, %08X, %08X) lr=%08X", lib, name, c->r[3], c->r[4], c->r[5],
                    c->r[6], c->lr);
    }
    c->r[3] = 0;
}
