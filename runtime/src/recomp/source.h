// Where the program comes from: the seam for the program loader.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ppc.h"

namespace recomp {

struct Program;

// A function of the program that one of ours takes the place of.
struct Native {
    uint32_t address;
    PpcFunc run;
};

struct Source {
    std::string path;  // of the player's copy: a compile process of its own (Windows) opens it again
    std::string id;    // hash of the files the program is made from: a different program is compiled again
    std::function<bool(Program& program, std::string& err)> load;  // fills it in, with program.patch applied
    std::vector<Native> natives;  // sorted by address
};
std::string hooks_text(const Source& source);  // the lines for Hooks (emit.h)

}  // namespace recomp
