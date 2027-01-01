#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <sys/ucontext.h>
#elif !defined(_WIN32)
#include <ucontext.h>
#endif
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <ctime>

#include <cstring>
#include <string>
#include <thread>

#ifdef __ANDROID__
#include <android/log.h>
#endif
namespace gfx {
const char* driver_info();  // vk/vk_window.h
const char* gpu_name();
bool driver_fallback();
}  // namespace gfx

#include "platform.h"
#include "runtime.h"
#include "crash_info.h"
#include "crash_redact.h"
#include "hardware.h"
#include "recomp/loader.h"
#include "recomp/missed.h"
#if defined(_WIN32) || defined(__APPLE__)
#include <pthread.h>
#else
#include <sys/prctl.h>
#endif

#ifndef _WIN32
static struct sigaction g_prev_action[NSIG];  // handlers before ours (Android: ART/debuggerd)
#endif
static int g_crash_fd = -1;
static timespec g_boot_time;     // for the time since start in a crash log
static char g_crash_name[64] = "captures/superpaperflip_%Y%m%d-%H%M%S.log";
#ifndef _WIN32
static std::atomic<int> g_crashing{0};
static std::atomic<pthread_t> g_crash_thread{};
#endif
#ifdef __ANDROID__

// While this file is there, the next start takes the system's GPU driver instead of the player's (MainActivity.java). It goes when
// the crash was in the game's code and the driver had no part in it.
static char g_driver_probe[512], g_driver_folder[512], g_hook_folder[512];

static bool in_driver(uintptr_t at) {
    Dl_info info{};
    if (!dladdr((const void*)at, &info) || !info.dli_fname) return false;
    const auto has = [&](const char* part) { return *part && strstr(info.dli_fname, part); };
    return has(g_driver_folder) || has(g_hook_folder) || has("libvulkan.so");
}

void watch_driver() {
    const auto take = [](char (&to)[512], const char* name, bool end) {
        std::string s = getenv(name) ? getenv(name) : "";
        while (end && s.ends_with('/')) s.pop_back();
        // Android has two names for the app's folder, so only the last two parts count
        if (const size_t last = s.rfind('/'); end && last != s.npos && last) s = s.substr(s.rfind('/', last - 1) + 1) + "/";
        snprintf(to, sizeof to, "%s", s.c_str());
    };
    take(g_driver_folder, "SUPERPAPERFLIP_GPU_DRIVER_DIR", true), take(g_hook_folder, "SUPERPAPERFLIP_GPU_HOOK_DIR", true), take(g_driver_probe, "SUPERPAPERFLIP_GPU_DRIVER_PROBE", false);
}

static void keep_driver(uintptr_t pc) {
    if (!*g_driver_probe || gfx::driver_fallback()) return;
    void* frames[64];
    const int count = platform::backtrace_of(frames, 64);
    uint32_t function, offset;
    bool game = crash_info::guest_function(pc, &function, &offset), driver = !game && in_driver(pc);
    for (int i = 0; i < count && !driver; i++) {
        const bool of_game = crash_info::guest_function((uintptr_t)frames[i], &function, &offset);
        game |= of_game;
        driver = !of_game && in_driver((uintptr_t)frames[i]);
    }
    if (game && !driver) unlink(g_driver_probe);
}
#endif

static crash_context::Redactor g_crash_redactor;  // players share these files: without their folder and user name

static void raw_crash_write(int, const char* buf, size_t n) {
    if (!n) return;
    write(2, buf, n);
    if (g_crash_fd >= 0) write(g_crash_fd, buf, n);
#ifdef __ANDROID__
    char part[1024];
    for (size_t at = 0; at < n;) {
        const size_t length = std::min<size_t>(n - at, sizeof part - 1);
        memcpy(part, buf + at, length);
        part[length] = 0;
        __android_log_write(ANDROID_LOG_ERROR, "superpaperflip", part);
        at += length;
    }
#endif
}

static void crash_write(const char* buf, int n) {
    if (n > 0) g_crash_redactor.write(g_crash_fd, std::string_view(buf, (size_t)n), raw_crash_write);
}

// " in libfoo.so+0x1A2A01 [symbol+0x12]" for a host address inside a loaded module (dladdr is not
// async-signal-safe, the same exposure as the backtrace)
static int describe_host(char* buf, size_t cap, uintptr_t addr) {
    Dl_info di{};
    uint32_t gf, off;
    if (crash_info::guest_function(addr, &gf, &off)) {
        int n = snprintf(buf, cap, " in game function %08X+%#x", gf, off);
        return n < 0 ? 0 : (size_t)n >= cap ? (int)cap - 1 : n;
    }
    if (!dladdr((const void*)addr, &di) || !di.dli_fname) return 0;
    const char* name = strrchr(di.dli_fname, '/');
    name = name ? name + 1 : di.dli_fname;
    int n = snprintf(buf, cap, " in %s+%#lx", name, (unsigned long)(addr - (uintptr_t)di.dli_fbase));
    if (di.dli_sname && n > 0 && (size_t)n < cap)
        n += snprintf(buf + n, cap - n, " [%s+%#lx]", di.dli_sname, (unsigned long)(addr - (uintptr_t)di.dli_saddr));
    return n < 0 ? 0 : (size_t)n >= cap ? (int)cap - 1 : n;
}

static char g_crash_path[96];
void crash_log_open() {
    mkdir("captures", 0755);
    time_t t = time(nullptr);
    struct tm tmv;
    localtime_r(&t, &tmv);
    strftime(g_crash_path, sizeof g_crash_path, g_crash_name, &tmv);
    g_crash_fd = open(g_crash_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
}
static void crash_ring_out(int, const char* s, size_t n) { crash_write(s, (int)n); }
void crash_log_close() {
    if (g_crash_fd < 0) return;
    close(g_crash_fd);
    g_crash_fd = -1;
    char buf[160];
    int n = snprintf(buf, sizeof buf, "[crash] wrote %s\n", g_crash_path);
    crash_write(buf, n);
}

int run_place(char* buf, int cap) {
    if (g_boot_time.tv_sec == 0 && g_boot_time.tv_nsec == 0) return snprintf(buf, cap, "no start time");
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    long secs = (long)(now.tv_sec - g_boot_time.tv_sec);
    int n = snprintf(buf, cap, "%ld min %ld s after start", secs / 60, secs % 60);
    return std::min(n, cap - 1);
}

// what every crash log says after its first line: GPU, thread, time, place, app and settings
void crash_log_details() {
    char buf[512];
    int n;
    // the GPU and its driver: many crashes are in a driver
    n = snprintf(buf, sizeof buf, "  GPU %s, driver %s\n", gfx::gpu_name(), gfx::driver_info());
    crash_write(buf, std::min<int>(n, sizeof buf - 1));
    {
        // the thread, how long the game ran, and where in the game it was
        char tname[17] = {};
#if defined(_WIN32) || defined(__APPLE__)
        pthread_getname_np(pthread_self(), tname, sizeof tname);
#else
        prctl(PR_GET_NAME, tname);
#endif
        n = snprintf(buf, sizeof buf, "  thread \"%s\", ", tname);
        n += run_place(buf + n, (int)sizeof buf - n);
        if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
        buf[n++] = '\n';
        crash_write(buf, n);
        const char* info = crash_info::text();
        crash_write(info, (int)strlen(info));
    }
}

extern "C" void superpaperflip_compile_journal_on_crash() __attribute__((weak));

static void crash_report(int sig, void* address, uintptr_t pc);

#ifndef _WIN32
static void crash_handler(int sig, siginfo_t* si, void* uctx) {
    if (g_crashing.exchange(1) != 0) {
        // another thread is writing the log: it gets its time. The same one: it failed at that
        if (!pthread_equal(g_crash_thread.load(), pthread_self())) {
            timespec ts{0, 100000000};
            for (int i = 0; i < 50; i++) nanosleep(&ts, nullptr);
        }
#ifdef __ANDROID__
        sigaction(sig, &g_prev_action[sig], nullptr);
        return;
#else
        _exit(128 + sig);
#endif
    }
    g_crash_thread = pthread_self();
    uintptr_t pc = 0;
#if defined(__aarch64__) && defined(__APPLE__)
    if (uctx) pc = (uintptr_t)((ucontext_t*)uctx)->uc_mcontext->__ss.__pc;
#elif defined(__x86_64__) && defined(__APPLE__)
    if (uctx) pc = (uintptr_t)((ucontext_t*)uctx)->uc_mcontext->__ss.__rip;
#elif defined(__aarch64__)
    if (uctx) pc = (uintptr_t)((ucontext_t*)uctx)->uc_mcontext.pc;
#elif defined(__x86_64__) && defined(__linux__)
    if (uctx) pc = (uintptr_t)((ucontext_t*)uctx)->uc_mcontext.gregs[REG_RIP];
#endif
    crash_report(sig, si->si_addr, pc);
#ifdef __ANDROID__
    keep_driver(pc);
    // hand the fault to the previous handler (debuggerd writes its tombstone): returning re-executes
    // the faulting instruction
    sigaction(sig, &g_prev_action[sig], nullptr);
    // but abort() takes the handler away before it raises the signal once more
    if (sig == SIGABRT && g_prev_action[sig].sa_flags & SA_SIGINFO && g_prev_action[sig].sa_sigaction) g_prev_action[sig].sa_sigaction(sig, si, uctx);
    return;
#else
    _exit(128 + sig);
#endif
}
#endif

static void crash_report(int sig, void* address, uintptr_t pc) {
    // a crash while compiling a shader or pipeline: noted so the next start leaves it out
    if (superpaperflip_compile_journal_on_crash) superpaperflip_compile_journal_on_crash();
    recomp::check_code_at_next_start();
    uintptr_t a = (uintptr_t)address;
    uint32_t ea;
    const bool guest = mem::guest_address(address, ea);
    crash_log_open();
    char buf[512];
    int n;
    if (sig == SIGABRT)  // si_addr means nothing here
        n = snprintf(buf, sizeof buf, "\nCRASH: signal %d (abort)\n", sig);
    else if (guest)
        n = snprintf(buf, sizeof buf, "\nCRASH: signal %d at guest address %08X\n", sig, ea);
    else
        n = snprintf(buf, sizeof buf, "\nCRASH: signal %d at host address %p\n", sig, address);
    crash_write(buf, n);
    log_crash_flush();
    crash_log_details();
    {
        char pn[200];
        int k = platform::process_numbers(pn, sizeof pn);
        crash_write("  process: ", 11);
        crash_write(pn, k);
        crash_write("\n", 1);
    }
    // the faulting instruction and the module holding it (a GPU driver, a Vulkan layer, the game code)
    char where[384];
    if (pc) {
        where[describe_host(where, sizeof where, pc)] = 0;
        n = snprintf(buf, sizeof buf, "  host pc %p%s\n", (void*)pc, where);
        crash_write(buf, std::min<int>(n, sizeof buf - 1));
    }
    if (sig != SIGABRT && !guest && describe_host(where, sizeof where, a)) {
        n = snprintf(buf, sizeof buf, "  fault address %p%s\n", address, where);
        crash_write(buf, std::min<int>(n, sizeof buf - 1));
    }
    uint32_t function, offset;
    if (guest && hardware::is_register(ea) && crash_info::guest_function(pc, &function, &offset)) {
        recomp::note_hardware(function, ea);
        n = snprintf(buf, sizeof buf, "  The function %08X uses the hardware register %08X, which the search for such accesses missed.\n"
                     "  Noted in missed.txt: from the next start on, the compiled function checks its addresses.\n", function, ea);
        crash_write(buf, n);
    }
    crash_write("  host backtrace:\n", 18);
    platform::print_backtrace(g_crash_fd);
    exception_report::note(g_crash_fd, crash_ring_out);
    crash_write("\n--- last log lines ---\n", 24);
    log_ring_write(g_crash_fd, crash_ring_out);
    crash_log_close();
}

void install_crash_handler() {
    clock_gettime(CLOCK_MONOTONIC, &g_boot_time);
    crash_info::capture_env();
#ifdef _WIN32
    g_crash_redactor.initialize(getenv("USERPROFILE"), getenv("USERNAME"));
#else
    g_crash_redactor.initialize(getenv("HOME"), getenv("USER"));
#endif
    if (const char* v = getenv("SUPERPAPERFLIP_APP_VERSION")) {
        std::string s;
        for (const char* p = v; *p && s.size() < 16; p++)
            if (isalnum((unsigned char)*p) || *p == '.' || *p == '-') s += *p;
        if (!s.empty()) snprintf(g_crash_name, sizeof g_crash_name, "captures/superpaperflip_%s_%%Y%%m%%d-%%H%%M%%S.log", s.c_str());
    }
#ifdef _WIN32
    platform::on_fault(crash_report);
#else
    static char altstack[1 << 16];
    stack_t ss{};
    ss.ss_sp = altstack;
    ss.ss_size = sizeof altstack;
    sigaltstack(&ss, nullptr);
    struct sigaction sa{};
    sa.sa_sigaction = crash_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    // SIGABRT too: aborts in a GPU driver or fatal() get a log of their own (then the previous
    // handler, debuggerd, as for the others)
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(sig, &sa, &g_prev_action[sig]);
#endif
}
