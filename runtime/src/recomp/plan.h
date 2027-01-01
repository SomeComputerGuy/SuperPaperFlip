// What a preparation compiles: the analysed program, and how it is cut into modules. On Windows each module is compiled
// by a process of its own, which gets the finished plan from the one that started it.
#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "codegen.h"
#include "emit.h"
#include "locals.h"
#include "missed.h"
#include "program.h"

namespace recomp {

struct CompileOptions;

// how the compilation of one module goes, in memory that the processes share
struct ModuleSlot {
    char object[64] = {};
    bool kept = false;
    EmitStats st;
    LocalsStats ls;
    ModuleProgress progress;
    char err[1024] = {};
};

struct Plan {
    Missed noted = missed();
    Program prog{.noted = noted};
    Hooks hooks;
    std::string cpu, features, tune;
    std::vector<std::vector<uint32_t>> modules;
    std::vector<std::string> names;

    Plan() = default;
    Plan(const Plan&) = delete;  // the program refers to what is noted here
    bool make(const CompileOptions& opt, std::string& err);
    bool compile(const CompileOptions& opt, size_t i, ModuleSlot& s) const;

    // all that compile() needs, for the same build of the app
    std::string write() const;
    // into an empty plan; false: it is not exactly what write() gave, whose sha1_hex is `sum`, or another build wrote it
    bool read(std::string_view all, const std::string& sum);
};

std::string sha1_hex(std::string_view s);

}  // namespace recomp
