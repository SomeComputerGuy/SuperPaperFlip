// SPDX-License-Identifier: MPL-2.0
#include "own_words.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

#include "../guest_map.h"
#include "../runtime.h"

namespace console::own_words {
namespace {

struct Word {
    std::string_view old, own;
};
constexpr Word kWords[] = {
    {"Controls", "Settings"},
    {"Steuerung", "Optionen"},
    {"Commandes", "R\xE9glages"},
    {"Controles", "Ajustes"},
    {"Comandi", "Opzioni"},
    // in the game's own encoding, with the reading above the characters
    {"\x82\xBB\x82\xA4\x82\xB3<r>\x95\xFB\x96\x40<R\x82\xD9\x82\xA4\x82\xD9\x82\xA4>", "\x82\xB9\x82\xC1\x82\xC4\x82\xA2<r>\x89\xE6\x96\xCA<R\x82\xAA\x82\xDF\x82\xF1>"},
    {"\uC870\uC791 \uBC29\uBC95", "\uC124\uC815"},
};
static_assert(std::ranges::all_of(kWords, [](const Word& w) { return w.own.size() <= w.old.size(); }));
constexpr std::string_view kName("sousa_02\0", 9);  // after a zero; looking for that first would stop at every one of a memory full of them

// A sign in 1-3 asks for "-" and 1, as before; the picture of "-" is that of "+" now.
constexpr std::string_view kSign = "<icon PAD_MINUS 0.67 ", kOwnSign = "<icon PAD_PLUS 0.670 ";
static_assert(kSign.size() == kOwnSign.size());

constexpr size_t kMinusPicture = 13, kPlusPicture = 14;
constexpr size_t kStrips = 3;  // so far from the end of the list is the strip with "+" for the screen's edge; the one with "-" follows

struct File {
    uint64_t at;
    uint32_t size;
    bool pictures;
};
std::vector<File> g_files;
bool g_on = false;

}  // namespace

void start(bool on) {
    g_on = on;
    g_files.clear();
    if (!on) return;
    const uint32_t table = ld32(guestmap::kTextBase + 0x38), count = ld32(table + 8), names = table + 12 * count;
    for (uint32_t i = 1; i < count; i++) {
        const uint32_t entry = table + 12 * i;
        const std::string_view name = (const char*)ppc_ptr(names + (ld32(entry) & 0xFFFFFF));
        const bool pictures = name == "wicon.bin";
        if (!ld8(entry) && (pictures || name == "global.txt" || name == "stg1.txt")) g_files.push_back({(uint64_t)ld32(entry + 4) << 2, ld32(entry + 8), pictures});
    }
}

void loaded(uint64_t at, uint32_t size, uint32_t to) {
    for (const File& f : g_files) {
        if (at < f.at || at >= f.at + f.size || at + size < f.at + f.size) continue;
        // its last part; the game loads a file as one piece of memory
        void* const file = ppc_ptr(to - (uint32_t)(at - f.at));
        if (f.pictures) change_pictures((uint8_t*)file, f.size);
        else change_text((char*)file, f.size);
    }
}

void state_loaded() {
    if (!g_on) return;
    for (const auto& [from, size] : {std::pair{guestmap::kTextBase, guestmap::kMem1Size}, {guestmap::kMem2Base, guestmap::kMem2Size}}) {
        change_text((char*)ppc_ptr(from), size);
        constexpr uint32_t kAligned = 32;  // as the disc is read
        for (uint32_t at = 0; at < size; at += kAligned) change_pictures((uint8_t*)ppc_ptr(from + at), size - at);
    }
}

void change_text(char* text, size_t size) {
    const std::string_view all(text, size);
    for (size_t at = 0; (at = all.find(kName, at)) != all.npos; at++) {  // in all memory the program's own list of names has it, too
        if (!at || text[at - 1]) continue;
        const size_t word = at + kName.size();
        for (const Word& w : kWords) {
            if (word + w.old.size() >= size || all.substr(word, w.old.size()) != w.old || text[word + w.old.size()]) continue;
            std::memset(text + word, ' ', w.old.size());
            std::memcpy(text + word, w.own.data(), w.own.size());
            break;
        }
    }
    for (size_t at = 0; (at = all.find(kSign, at)) != all.npos; at++) std::memcpy(text + at, kOwnSign.data(), kOwnSign.size());
}

bool change_pictures(uint8_t* file, size_t size) {
    constexpr size_t kDescription = 12;
    const auto number = [&](size_t i) { return size_t(file[2 * i] << 8 | file[2 * i + 1]); };
    if (size < 2 * (kPlusPicture + 2)) return false;
    const size_t count = number(0), first = 2 * (count + 1);
    if (count <= kPlusPicture + kStrips || size < first || number(1) != first || number(kMinusPicture) != first + kDescription * (kMinusPicture - 1)) return false;
    bool changed = false;
    for (const size_t i : {kMinusPicture, count - kStrips}) {  // and the next one; each by itself, as an older version changed only the first two
        if (number(i + 2) != number(i + 1) + kDescription) continue;
        std::swap_ranges(file + 2 * (i + 1), file + 2 * (i + 2), file + 2 * (i + 2));
        changed = true;
    }
    return changed;
}

}  // namespace console::own_words
