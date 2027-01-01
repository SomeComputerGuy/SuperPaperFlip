// The game's program as the recompiler sees it: code, imports, and the function boundaries found by
// analysis. A program loader fills it in (compile.h, Source).
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "missed.h"

namespace recomp {

struct Import {
    std::string lib, name;  // e.g. "os", "OSCreateThread"
    bool function;          // else data
    uint32_t dataAddr = 0;  // data imports: runtime-owned storage
};

// Changes to the executable before analysis. Byte
// writes into .text, and new code in a code cave (a second code region below .text) with the entries
// reached only through pointers.
struct CodePatch {
    struct Write {
        uint32_t addr;
        std::vector<uint8_t> bytes;
    };
    std::vector<Write> writes;  // anywhere; those in .text and the cave change the code
    uint32_t caveLo = 0, caveHi = 0;
    std::vector<uint32_t> entries;
    std::string key;  // for the code cache key ("" without patches)
};
// the patch in use (set once at startup, before the code is compiled or loaded)
void set_code_patch(const CodePatch* p);
const CodePatch* code_patch();

// A part of the program with contents (no BSS).
struct Section {
    uint32_t addr;
    bool code;
    std::vector<uint8_t> bytes;  // as in the console's memory
    bool relocated = false;      // the loader knows which words are pointers (Program::codePointers)
    uint32_t end() const { return addr + (uint32_t)bytes.size(); }
};

struct Program {
    const CodePatch* patch = code_patch();  // for the loader to apply (nullptr: the program as it is)
    const Missed& noted = missed();         // by earlier runs

    std::string sha256;
    uint32_t entry = 0;  // entry point
    std::vector<Section> sections;  // code and data as loaded and linked, sorted by address
    struct Area {
        uint32_t lo, hi;
        std::vector<uint32_t> words;  // host order
    };
    std::vector<Area> areas;  // the sections with code
    void add(Section section);  // may not overlap another one
    void change(const CodePatch& patch);  // its writes, each inside one section
    std::vector<uint32_t> codePointers;       // code addresses that relocations put into the program
    std::map<uint32_t, uint32_t> functionIndex;  // the program's own list of functions: start -> end
    uint32_t caveLo = 0, caveHi = 0;  // code cave (CodePatch), empty without one
    std::vector<uint32_t> caveWords;
    std::vector<bool> caveIsCode;  // per cave word: reached by control flow (functions end where data starts)
    const Area* area(uint32_t a) const {
        for (const Area& x : areas)
            if (a >= x.lo && a < x.hi) return &x;
        return nullptr;
    }
    bool inCave(uint32_t a) const { return a >= caveLo && a < caveHi; }
    uint32_t word(uint32_t a) const {
        const Area* x = area(a);
        return x ? x->words[(a - x->lo) >> 2] : caveWords[(a - caveLo) >> 2];
    }
    bool inText(uint32_t a) const { return inCave(a) || area(a); }

    std::map<uint32_t, Import> imports;                   // slot address -> import
    std::map<uint32_t, uint32_t> importCalls;             // call site -> slot (REL24 into an import)
    std::set<uint32_t> undefCalls;                        // calls to $UNDEF
    std::map<uint32_t, uint16_t> immOverride;             // instruction -> relocated 16-bit immediate
    struct JumpTable {
        uint32_t table;
        std::vector<uint32_t> targets;  // its contents
    };
    std::map<uint32_t, JumpTable> jumpTables;  // by the address of the jump (bcctr)
    // Instructions that access hardware registers. Without `sure` the address is another one on some ways to the
    // instruction, or unknown (0), only that it is a register's.
    struct Hardware {
        uint32_t address;
        bool sure;
        bool pipe() const { return sure && address >> 12 == 0xCC008; }  // takes the graphics commands
    };
    std::map<uint32_t, Hardware> hardware;
    std::set<uint32_t> checked;    // functions that have to check each address
    std::set<uint32_t> dataWords;  // words in the code that nothing reaches

    std::vector<uint32_t> entries;  // function entry points, sorted
    uint32_t funcOf(uint32_t a) const;   // entry of the function containing a (0 if none)
    uint32_t funcEnd(uint32_t start) const;  // next entry or the end of its code region
    // after the loader has filled in the sections, the imports, and as entries the functions it knows: finds
    // the other function entries, the jump tables and the data between the functions (finder.cpp). false:
    // something doesn't fit, such as a jump table with fewer entries than its bounds check allows
    bool discover(std::string& err);
    struct Found {
        int rounds = 0;
        size_t indirectJumps = 0;   // jumps to an address known only when the program runs
        size_t callsToNothing = 0;  // calls of an address without code
        size_t registersPassed = 0;  // calls with the address of a register
    } found;
    void forget_code();

    uint32_t sda2 = 0, sda = 0;  // r2 and r13 in the whole game, once the start-up code has set them (0: not known)

    template <typename F>
    void for_each_word(F f) const {  // the code, then the code cave
        for (const Area& x : areas)
            for (size_t i = 0; i < x.words.size(); i++) f(x.lo + 4 * (uint32_t)i, x.words[i]);
        for (size_t i = 0; i < caveWords.size(); i++)
            if (caveIsCode[i]) f(caveLo + 4 * (uint32_t)i, caveWords[i]);
    }
};

}  // namespace recomp
