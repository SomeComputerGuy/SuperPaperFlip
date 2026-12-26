// Function discovery (see program.h).
#include "program.h"
#include "decode.h"

#include <algorithm>

namespace recomp {
namespace {

int32_t sext(uint32_t v, int bits) { return (int32_t)(v << (32 - bits)) >> (32 - bits); }

// static target of a non-linking b/bc (0xFFFFFFFF if none)
uint32_t branch_target(uint32_t addr, uint32_t w) {
    uint32_t op = w >> 26;
    if (op == 18 && !(w & 1)) return (uint32_t)(sext(w & 0x03FFFFFC, 26) + (w & 2 ? 0 : (int32_t)addr));
    if (op == 16 && !(w & 1)) return (uint32_t)(sext(w & 0xFFFC, 16) + (w & 2 ? 0 : (int32_t)addr));
    return 0xFFFFFFFFu;
}

bool no_fallthrough(uint32_t w) {
    uint32_t op = w >> 26;
    if (op == 18) return !(w & 1);
    if (op == 16) return !(w & 1) && (w & 0x02800000u) == 0x02800000u;
    if (op == 19 && (((w >> 1) & 0x3FF) == 16 || ((w >> 1) & 0x3FF) == 528))
        return !(w & 1) && (w & 0x02800000u) == 0x02800000u;
    return false;
}

const CodePatch* g_patch = nullptr;

}  // namespace

void set_code_patch(const CodePatch* p) { g_patch = p; }
const CodePatch* code_patch() { return g_patch; }

uint32_t Program::funcOf(uint32_t a) const {
    auto it = std::upper_bound(entries.begin(), entries.end(), a);
    return it == entries.begin() ? 0 : *(it - 1);
}

uint32_t Program::funcEnd(uint32_t start) const {
    uint32_t regionEnd = textHi;
    if (start >= caveLo && start < caveHi) {  // a cave function ends where its instructions do
        regionEnd = start + 4;
        while (regionEnd < caveHi && caveIsCode[(regionEnd - caveLo) >> 2]) regionEnd += 4;
    }
    auto it = std::upper_bound(entries.begin(), entries.end(), start);
    return it == entries.end() || *it > regionEnd ? regionEnd : *it;
}

void Program::discover() {
    // function entries: the loader's (address-taken code), the entry point and call targets
    std::set<uint32_t> e(entries.begin(), entries.end());
    e.insert(entry);
    if (patch)
        for (uint32_t a : patch->entries)
            if (inText(a)) e.insert(a);
    for_each_word([&](uint32_t a, uint32_t w) {
        uint32_t op = w >> 26;
        if ((op != 18 && op != 16) || !(w & 1) || importCalls.count(a) || undefCalls.count(a)) return;
        uint32_t t = (uint32_t)((op == 18 ? sext(w & 0x03FFFFFC, 26) : sext(w & 0xFFFC, 16)) + (w & 2 ? 0 : (int32_t)a));
        if (inText(t)) e.insert(t);
    });
    entries.assign(e.begin(), e.end());
    // branch targets that land inside another function become entries (tail calls)
    fixpointRounds = 0;
    for (;;) {
        std::set<uint32_t> add;
        for_each_word([&](uint32_t a, uint32_t w) {
            uint32_t t = branch_target(a, w);
            if (t == 0xFFFFFFFFu || !inText(t) || std::binary_search(entries.begin(), entries.end(), t)) return;
            if (funcOf(t) != funcOf(a) || (t >= caveLo && t < caveHi) != (a >= caveLo && a < caveHi)) add.insert(t);
        });
        fixpointRounds++;
        if (add.empty()) break;
        std::set<uint32_t> all(entries.begin(), entries.end());
        all.insert(add.begin(), add.end());
        entries.assign(all.begin(), all.end());
    }
    std::set<uint32_t> live(entries.begin(), entries.end());
    for (auto& [b, jt] : jumpTables)
        for (uint32_t i = 0; i < jt.count; i++) live.insert(jt.table + jt.size * i);
    for (auto& [a, v] : importCalls) live.insert(a);
    for (uint32_t a : undefCalls) live.insert(a);
    for (auto& [a, v] : immOverride) live.insert(a);
    for (size_t i = 0; i < caveWords.size(); i++)
        if (caveIsCode[i]) live.insert(caveLo + 4 * (uint32_t)i);
    std::vector<uint32_t> work(live.begin(), live.end());
    while (!work.empty()) {
        uint32_t a = work.back();
        work.pop_back();
        if (!inText(a)) continue;
        uint32_t w = word(a);
        uint32_t t = importCalls.count(a) || undefCalls.count(a) ? 0xFFFFFFFFu : branch_target(a, w);
        if (t != 0xFFFFFFFFu && inText(t) && !live.count(t)) {
            live.insert(t);
            work.push_back(t);
        }
        if (!no_fallthrough(w) && inText(a + 4) && !live.count(a + 4)) {
            live.insert(a + 4);
            work.push_back(a + 4);
        }
    }
    dataWords.clear();
    for (size_t i = 0; i < words.size(); i++) {
        uint32_t a = textLo + 4 * (uint32_t)i;
        if (!live.count(a) && decode(words[i]).kind == Kind::Unhandled) dataWords.insert(a);
    }
}

void Program::forget_code() {
    words = std::vector<uint32_t>();
    caveWords = std::vector<uint32_t>();
    caveIsCode = std::vector<bool>();
    importCalls.clear();
    undefCalls.clear();
    immOverride.clear();
    jumpTables.clear();
    dataWords.clear();
}

}  // namespace recomp
