// Loading the game code recompiled on the device (compile.h) from the code cache: ORC/JITLink
// links the object files into executable memory (Android doesn't let an app dlopen files it
// wrote), then the table of functions of recomp_table.h is filled.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "compile.h"

namespace recomp {

std::string machine_name();
std::string code_base_key(const Source& source);
std::string code_part_key();
// changes with everything that makes the code be prepared again; a release tells its own (tools/release/code_mark.sh)
std::string code_mark();
// for the code in `dir`, with what earlier runs noted there (missed.h)
std::string code_cache_key(const Source& source, const std::string& dir);
// true if `dir` holds all code for `key`
bool code_cache_ready(const std::string& dir, const std::string& key);
void check_code_at_next_start();  // after a crash: code_cache_ready() then reads all of the loaded code. For a signal handler
// what the analysis found, for load_game_code; its place is beside the code of `key`
void keep_functions(const std::string& dir, const std::string& key, const Program& program);
// before compiling into `dir`
void begin_code_cache(const std::string& dir);
bool finish_code_cache(const std::string& dir, const std::string& key, const std::vector<std::string>& objects, std::string& err);

// links the objects of the current code_cache_key in `dir` and fills g_recomp_funcs;
// false and `err` on failure
bool load_game_code(const Source& source, const std::string& dir, std::string& err);

}  // namespace recomp
