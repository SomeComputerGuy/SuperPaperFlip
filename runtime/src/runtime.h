// Guest memory, logging and the folders of the game.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

#include "ppc.h"
#include "exception_report.h"

// ---- guest memory: the 4 GiB address space of the console, at PPC_MEM_BASE (ppc.h) ----
namespace mem {
bool init(std::string* why = nullptr);  // false: `why` has the step that failed and the system's error
void index_functions();  // the loaded game code into g_ppc_text_table
bool guest_address(const void* host, uint32_t& ea);  // false: not in the guest's address space
inline uint8_t* ptr(uint32_t ea) { return PPC_MEM_BASE + ea; }
}  // namespace mem

// ---- logging ----
void log_msg(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
[[noreturn]] void fatal(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#define LOG(...) log_msg(__VA_ARGS__)
bool log_flush();
extern void (*g_before_end)();
[[noreturn]] void end_process(int status);
void log_crash_flush();
void log_ring_write(int fd, void (*out)(int, const char*, size_t));

// ---- configuration ----
namespace config {
extern std::string game_dir;   // the player's copy of the game
extern std::string save_dir;   // host directory for save data
extern std::string states_dir;  // for save states
extern std::string cache_dir;  // host directory for shader caches ("" = platform default)
extern std::string code_dir;   // the compiled game code
inline std::string pictures_file() { return code_dir + "-pictures"; }  // redraw/pictures.h
extern std::string language;   // of the app, two letters: that of the game if its disc has it
}

// ---- crash logs (main.cpp) ----
#ifdef __ANDROID__
void watch_driver();  // once the player's GPU driver is chosen: a crash of the game alone must not cost it
#endif
void install_crash_handler();  // logs go to "captures" in the current folder
