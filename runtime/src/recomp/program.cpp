#include "program.h"

#include <algorithm>

namespace recomp {
static const CodePatch* g_patch = nullptr;

void set_code_patch(const CodePatch* p) { g_patch = p; }
const CodePatch* code_patch() { return g_patch; }

void Program::add(Section s) {
    if (s.code) {
        Area x{s.addr, s.end(), std::vector<uint32_t>(s.bytes.size() / 4)};
        for (size_t i = 0; i < x.words.size(); i++)
            x.words[i] = (uint32_t)s.bytes[4 * i] << 24 | (uint32_t)s.bytes[4 * i + 1] << 16 | (uint32_t)s.bytes[4 * i + 2] << 8 | s.bytes[4 * i + 3];
        areas.insert(std::upper_bound(areas.begin(), areas.end(), s.addr, [](uint32_t a, const Area& b) { return a < b.lo; }), std::move(x));
    }
    sections.insert(std::upper_bound(sections.begin(), sections.end(), s.addr, [](uint32_t a, const Section& b) { return a < b.addr; }), std::move(s));
}

void Program::change(const CodePatch& p) {
    for (const CodePatch::Write& w : p.writes) {
        for (Section& s : sections)
            if (w.addr >= s.addr && w.addr + w.bytes.size() <= s.end()) std::copy(w.bytes.begin(), w.bytes.end(), s.bytes.begin() + (w.addr - s.addr));
        for (Area& x : areas)
            for (size_t i = 0; i < w.bytes.size(); i++)
                if (const uint32_t a = w.addr + (uint32_t)i; a >= x.lo && a < x.hi) {
                    const uint32_t shift = 24 - 8 * (a & 3);
                    uint32_t& word = x.words[(a - x.lo) >> 2];
                    word = (word & ~(0xFFu << shift)) | (uint32_t)w.bytes[i] << shift;
                }
    }
}

uint32_t Program::funcOf(uint32_t a) const {
    auto it = std::upper_bound(entries.begin(), entries.end(), a);
    return it == entries.begin() ? 0 : *(it - 1);
}

uint32_t Program::funcEnd(uint32_t start) const {
    const Area* x = area(start);
    uint32_t regionEnd = x ? x->hi : 0;
    if (inCave(start)) {  // a cave function ends where its instructions do
        regionEnd = start + 4;
        while (regionEnd < caveHi && caveIsCode[(regionEnd - caveLo) >> 2]) regionEnd += 4;
    }
    auto it = std::upper_bound(entries.begin(), entries.end(), start);
    return it == entries.end() || *it > regionEnd ? regionEnd : *it;
}

void Program::forget_code() {
    sections = std::vector<Section>();
    areas = std::vector<Area>();
    caveWords = std::vector<uint32_t>();
    caveIsCode = std::vector<bool>();
    importCalls.clear();
    undefCalls.clear();
    immOverride.clear();
    jumpTables.clear();
    dataWords.clear();
}

}  // namespace recomp
