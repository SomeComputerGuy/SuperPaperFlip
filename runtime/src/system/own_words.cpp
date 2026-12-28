// SPDX-License-Identifier: MPL-2.0
#include "own_words.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "../guest_map.h"
#include "../runtime.h"

namespace console::own_words {
namespace {

struct Word {
    const char* language;  // the folder of its messages
    std::string_view old, own;
};
constexpr Word kWords[] = {
    {"US", "Controls", "Settings"},
    {"UK", "Controls", "Settings"},
    {"GE", "Steuerung", "Optionen"},
    {"FR", "Commandes", "R\xE9glages"},
    {"SP", "Controles", "Ajustes"},
    {"IT", "Comandi", "Opzioni"},
    // in the game's own encoding, with the reading above the characters
    {"JP", "\x82\xBB\x82\xA4\x82\xB3<r>\x95\xFB\x96\x40<R\x82\xD9\x82\xA4\x82\xD9\x82\xA4>", "\x82\xB9\x82\xC1\x82\xC4\x82\xA2<r>\x89\xE6\x96\xCA<R\x82\xAA\x82\xDF\x82\xF1>"},
    {"KR", "\uC870\uC791 \uBC29\uBC95", "\uC124\uC815"},
};
static_assert(std::ranges::all_of(kWords, [](const Word& w) { return w.own.size() <= w.old.size(); }));
constexpr std::string_view kName("\0sousa_02\0", 10);

struct File {
    uint64_t at;
    uint32_t size;
    std::string language;
};
std::vector<File> g_files;

}  // namespace

void start(bool on) {
    g_files.clear();
    if (!on) return;
    const uint32_t table = ld32(guestmap::kTextBase + 0x38), count = ld32(table + 8), names = table + 12 * count;
    const auto name = [&](uint32_t entry) { return (const char*)ppc_ptr(names + (ld32(entry) & 0xFFFFFF)); };
    std::string folder;
    for (uint32_t i = 1; i < count; i++) {
        const uint32_t entry = table + 12 * i;
        if (ld8(entry)) folder = name(entry);
        else if (!std::strcmp(name(entry), "global.txt")) g_files.push_back({(uint64_t)ld32(entry + 4) << 2, ld32(entry + 8), folder});
    }
}

void loaded(uint64_t at, uint32_t size, uint32_t to) {
    for (const File& f : g_files) {
        if (at < f.at || at >= f.at + f.size || at + size < f.at + f.size) continue;
        // its last part; the game loads a file as one piece of memory
        change(f.language.c_str(), (char*)ppc_ptr(to - (uint32_t)(at - f.at)), f.size);
    }
}

void change(const char* language, char* text, size_t size) {
    for (const Word& w : kWords) {
        if (std::strcmp(w.language, language)) continue;
        const size_t at = std::string_view(text, size).find(kName);
        if (at == std::string_view::npos) return;
        const size_t word = at + kName.size();
        if (word + w.old.size() >= size || std::memcmp(text + word, w.old.data(), w.old.size()) || text[word + w.old.size()]) return;
        std::memset(text + word, ' ', w.old.size());
        std::memcpy(text + word, w.own.data(), w.own.size());
        return;
    }
}

}  // namespace console::own_words
