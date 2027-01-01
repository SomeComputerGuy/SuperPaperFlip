// Host OS services that differ between Linux, Android, macOS and Windows.
#pragma once
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace platform {

inline const bool g_always_detailed_log = getenv("SUPERPAPERFLIP_PERF_LOG") != nullptr;
inline std::atomic<bool> g_detailed_log{g_always_detailed_log};
inline bool detailed_log() { return g_detailed_log.load(std::memory_order_relaxed); }
inline void set_detailed_log(bool on) { g_detailed_log = on || g_always_detailed_log; }

// fsync() for files that must outlast a power failure: a Mac's leaves them in the drive's own memory
inline int flush(int fd) {
#ifdef __APPLE__
    if (fcntl(fd, F_FULLFSYNC) == 0) return 0;  // not every drive can do that
#endif
    return fsync(fd);
}

// name of the calling thread, as shown by debuggers and profilers (truncated to 15 characters on Linux)
void set_thread_name(const char* name);
void set_thread_high_priority();
void prefer_big_cores();
int thread_id();
void set_background_priority(int thread, bool background);
class LowPriority {
public:
    LowPriority();
    ~LowPriority() { end(); }
    LowPriority(const LowPriority&) = delete;
    LowPriority& operator=(const LowPriority&) = delete;
    void end();

private:
    int before_ = 0;
    bool lowered_ = false;
};
// once per frame of the game (render thread): reports the frame's CPU work of the game, render and present
// threads to Android's performance hint session (no-op elsewhere)
void perf_hint_frame(int64_t step_ns);  // from one of the game's pictures to the next

// reserve `size` bytes at exactly `addr`, where every access faults; false if the range is taken (last_error)
bool reserve(void* addr, size_t size);
// zero-filled read/write memory in a reserved range; with `mirror`, the same pages are there as well
bool map_memory(void* addr, void* mirror, size_t size);
// whole pages of such memory
size_t page_size();
bool may_write(void* addr, size_t size, bool on);
// What to do when a thread writes to a page that may not be written: `written` runs in place of it, as in a signal handler, and the thread
// tries again if that returns true. To be called once, after install_crash_handler().
void catch_writes(bool (*written)(void* address));
void* room_for(size_t size);  // addresses for so much; memory only where it is used
std::string last_error();  // of the system, for the ones above
void trim_heap();
#ifdef _WIN32
void image_id(uint8_t out[16]);
void on_fault(void (*report)(int signal, void* address, uintptr_t pc));
void* share_memory(size_t size, std::string& name);
void* shared_memory(const std::string& name, size_t& size);
void end_shared_memory(void* memory, const std::string& name);
int start_child(const std::vector<std::string>& arguments, const std::string& memory);
uint64_t free_space(const std::string& folder);
std::string local_folder();
std::string font_folder();
void log_to(const std::string& file);
#endif
#if defined(_WIN32) || defined(__APPLE__)
uint64_t child_memory(int process);
double child_seconds(int process);
uint64_t available_memory();
uint64_t total_memory();
#endif
#ifdef __APPLE__
bool memory_short();
#endif

// write a line to the platform log (stderr; Android: logcat as well)
void log_line(const char* line);

// the process's memory mappings (and the system's limit), threads and memory, as one line into buf;
// async-signal-safe (reads /proc with plain syscalls). A GPU driver has failed to mprotect a
// new thread's stack with "out of memory", which may be the mapping limit rather than RAM.
int process_numbers(char* buf, int size);

// print a host backtrace of the calling thread to stderr (async-signal-safe enough for the crash handler)
void print_backtrace(int fd = -1);  // also into fd (a crash log) when >= 0
#ifdef __ANDROID__
int backtrace_of(void** frames, int max);  // of the calling thread, signal safe as print_backtrace()
#endif

#ifndef __ANDROID__
int start_again(char** argv);
bool lock_file(const std::string& path, bool must = true);
void unlock_file(const std::string& path = "");  // "": all
std::string program_file();
void use_program(const std::string& file);  // which start_again starts, in place of this one
#endif

}  // namespace platform
