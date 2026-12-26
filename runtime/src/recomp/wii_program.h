// The program of a Wii game: the main program (DOL) and the add-on module (REL), which is linked for a
// fixed address here instead of on the game's heap by its OSLink.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "program.h"

namespace wii {

using Bytes = std::vector<uint8_t>;

// the LZ10 format of the console's CXUncompressLZ
bool unpack_lz(const Bytes& packed, Bytes& out, std::string& err);

struct Module {
    struct Section {
        uint32_t offset, addr, size;  // offset in the file, 0: BSS
        bool code;
    };
    std::string sha1;  // of the unpacked file, before linking
    uint32_t base = 0;
    Bytes image;       // the whole file with its sections linked; header and tables are unchanged
    uint32_t bss = 0, bssSize = 0;
    std::vector<Section> sections;
    std::vector<uint32_t> codePointers;  // targets in its own code and in others', not checked
    size_t relocations = 0;
};

// links the unpacked file for `base`, with the BSS right behind it
bool link_module(Bytes file, uint32_t base, uint32_t limit, Module& out, std::string& err);

// main program and packed module (none: empty) into `out`, with the module at guestmap::kModuleBase; the
// functions are not looked for yet (Program::discover)
bool load_program(const Bytes& dol, const Bytes& packedModule, recomp::Program& out, std::string& err);

}  // namespace wii
