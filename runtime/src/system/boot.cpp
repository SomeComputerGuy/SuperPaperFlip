// SPDX-License-Identifier: MPL-2.0
#include "boot.h"

#include <cstring>

#include "../guest_map.h"
#include "ppc.h"

namespace console {

bool load_start_state(const recomp::Program& program, disc::Partition& disc, std::string& err) {
    constexpr uint32_t kMem1 = guestmap::kTextBase;
    uint8_t header[0x440];
    if (!disc.read(0, sizeof header, header)) return err = "cannot read the disc", false;
    Region region;
    if (memcmp(header, "R8P", 3) || !region_of((char)header[3], region)) return err = "another game: " + std::string((const char*)header, 6), false;
    const auto word = [&](uint32_t at) { return (uint32_t)header[at] << 24 | header[at + 1] << 16 | header[at + 2] << 8 | header[at + 3]; };
    if (disc.title_metadata().size() < 0x18C) return err = "the disc's title metadata is damaged", false;
    const uint32_t system = disc.title_metadata()[0x18B];  // the version of the console's system (IOS) it wants

    for (const recomp::Section& s : program.sections)
        if (s.addr >= kMem1 && s.end() <= kMem1 + guestmap::kMem1Size) memcpy(ppc_ptr(s.addr), s.bytes.data(), s.bytes.size());

    memcpy(ppc_ptr(kMem1), header, 0x20);
    const uint32_t table_size = word(0x428) << 2, table = (kHandlerStackTop - kHandlerStackSize - table_size) & ~0x1Fu;
    if (table_size > 0x400000 || !disc.read((uint64_t)word(0x424) << 2, table_size, ppc_ptr(table))) return err = "cannot read the disc's file table", false;

    static_assert(kHandlerStackTop == guestmap::kTextBase + guestmap::kMem1Size);
    const struct { uint32_t at, value; } words[] = {
        // left by the disc's loader
        {0x0020, 0x0D15EA5E},  // started from a disc
        {0x0024, 1},
        {0x0028, guestmap::kMem1Size},
        {0x002C, 0x23},        // a console as sold
        {0x0034, table},       // where the free memory ends
        {0x0038, table}, {0x003C, table_size},
        {0x00CC, 0},           // television format; the game's video library sets it again from the video chip
        {0x00F0, guestmap::kMem1Size},
        {0x00F8, 243000000}, {0x00FC, 729000000},  // clock rates of bus and processor
        // left by the console's system
        {0x3100, guestmap::kMem1Size}, {0x3104, guestmap::kMem1Size}, {0x3108, kMem1 + guestmap::kMem1Size},
        {0x310C, 0}, {0x3110, table},  // free memory in MEM1; 0: behind the program
        {0x3118, guestmap::kMem2Size}, {0x311C, guestmap::kMem2Size}, {0x3120, 0x93400000},
        {0x3124, 0x90000800}, {0x3128, 0x933E0000},  // free memory in MEM2
        {0x3130, 0x933E0000}, {0x3134, 0x93400000},  // buffer for requests to the system
        {0x3138, 0x11},        // version of the graphics chip
        {0x3140, system << 16 | 0x0A00}, {0x3144, 0x00062507},  // the running system: version and date
        {0x3148, 0x93600000}, {0x314C, 0x93620000},
        {0x3158, 0xFF01},
        {0x3180, word(0)}, {0x3184, 0x80000000},
        {0x3188, system << 16 | 0x0A00},  // the system version the game wants: the running one
    };
    for (const auto& w : words) st32(kMem1 + w.at, w.value);
    st16(kMem1 + 0x30E6, 0x8201);
    st8(kMem1 + 0x315C, 0x80);
    st16(kMem1 + 0x315E, 0x0113);
    const auto setting = make_setting_txt(region);
    memcpy(ppc_ptr(kMem1 + 0x3800), setting.data(), setting.size());
    return true;
}

}  // namespace console
