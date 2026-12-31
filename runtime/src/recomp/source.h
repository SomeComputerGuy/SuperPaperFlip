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
    PpcFunc* own = nullptr;  // if set: gets the translation of the game's function
    bool exact = false;      // it only does the same faster: the interpreter runs the game's
};
// An instruction of the program that one of our functions runs before. It may read and change the registers. With `to`, a
// later instruction of the same function, it finds its address in Cpu::pc; if it puts 0 there, the program goes on at that one.
struct Site {
    uint32_t address;
    PpcFunc run;
    uint32_t to = 0;
    uint32_t when = 0;  // address of a word: it runs only while that isn't 0, and costs next to nothing otherwise; 0: always
};

struct Source {
    std::string path;  // of the player's copy: a compile process of its own (Windows) opens it again
    std::string id;    // hash of the files the program is made from: a different program is compiled again
    std::function<bool(Program& program, std::string& err)> load;  // fills it in, with program.patch applied
    std::vector<Native> natives;  // sorted by address
    std::vector<Site> sites;      // sorted by address
};
std::string hooks_text(const Source& source);  // the lines for Hooks (emit.h)

}  // namespace recomp
