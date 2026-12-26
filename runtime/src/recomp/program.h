// The game's program as the recompiler sees it: code, imports, and the function boundaries found by
// analysis. A program loader fills it in (compile.h, Source).
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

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

struct Program {
    const CodePatch* patch = code_patch();  // for the loader to apply (nullptr: the program as it is)

    std::string sha256;
    uint32_t entry = 0;  // entry point
    uint32_t textLo = 0, textHi = 0;
    std::vector<uint32_t> words;  // the code, host order
    uint32_t caveLo = 0, caveHi = 0;  // code cave (CodePatch), empty without one
    std::vector<uint32_t> caveWords;
    std::vector<bool> caveIsCode;  // per cave word: reached by control flow (functions end where data starts)
    uint32_t word(uint32_t addr) const { return addr >= textLo ? words[(addr - textLo) >> 2] : caveWords[(addr - caveLo) >> 2]; }
    bool inText(uint32_t a) const { return (a >= textLo && a < textHi) || (a >= caveLo && a < caveHi); }

    std::map<uint32_t, Import> imports;                   // slot address -> import
    std::map<uint32_t, uint32_t> importCalls;             // call site -> slot (REL24 into an import)
    std::set<uint32_t> undefCalls;                        // calls to $UNDEF
    std::map<uint32_t, uint16_t> immOverride;             // instruction -> relocated 16-bit immediate
    struct JumpTable { uint32_t table, count, size; };
    std::map<uint32_t, JumpTable> jumpTables;
    std::set<uint32_t> dataWords;

    std::vector<uint32_t> entries;  // function entry points, sorted
    uint32_t funcOf(uint32_t a) const;   // entry of the function containing a (0 if none)
    uint32_t funcEnd(uint32_t start) const;  // next entry or the end of its code region
    int fixpointRounds = 0;
    // after the loader has filled in the code, the imports, the jump tables, and as entries the code
    // whose address is taken: finds the other function entries and the data between the functions
    void discover();
    void forget_code();

private:
    template <typename F>
    void for_each_word(F f) const {  // .text, then the code cave
        for (size_t i = 0; i < words.size(); i++) f(textLo + 4 * (uint32_t)i, words[i]);
        for (size_t i = 0; i < caveWords.size(); i++)
            if (caveIsCode[i]) f(caveLo + 4 * (uint32_t)i, caveWords[i]);
    }
};

}  // namespace recomp
