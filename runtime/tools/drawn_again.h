// SPDX-License-Identifier: MPL-2.0
// headless --drawn-again: what the pictures that draw a step once more (system/rate.h) leave changed in the console's memory, and
// the instructions that wrote it. Interpreted only. What other threads and interrupts write meanwhile would have come at 60, too.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "guest_map.h"
#include "recomp/interpreter.h"
#include "runtime.h"
#include "system/interrupts.h"
#include "system/rate.h"
#include "system/threads.h"

namespace drawn_again {

struct Word { uint32_t old, writer, picture; };  // writer: the instruction, 0: others
struct Found { uint32_t pictures = 0, last = 0, address = 0, before = 0, after = 0, field = 0; std::set<uint32_t> words; std::vector<uint32_t> calls; };

constexpr uint32_t kWords = (guestmap::kTextSize + guestmap::kMem2Size + guestmap::kLockedCacheSize) / 4;
inline Word* g_words = nullptr;
inline uint8_t* g_copy = nullptr;  // of the whole memory, for what no instruction wrote
inline std::vector<uint32_t> g_written;
inline std::map<uint32_t, Found> g_found;   // by writer; below 0x1000: written by none, by 1/4096 of the memory
inline std::map<uint32_t, std::vector<uint32_t>> g_calls;
inline uint32_t g_picture = 0, g_part = 0, g_thread = 0, g_stack = 0, g_each = 16;
inline uint64_t g_sum = 0, g_most = 0;
inline FILE* g_out = nullptr;

inline uint32_t index(uint32_t a) {  // of the word
    if (a - guestmap::kLockedCache < guestmap::kLockedCacheSize) return (guestmap::kTextSize + guestmap::kMem2Size + a - guestmap::kLockedCache) / 4;
    a &= ~guestmap::kUncached;
    if (a - guestmap::kTextBase < guestmap::kTextSize) return (a - guestmap::kTextBase) / 4;
    if (a - guestmap::kMem2Base < guestmap::kMem2Size) return (guestmap::kTextSize + a - guestmap::kMem2Base) / 4;
    return ~0u;
}
inline uint32_t address(uint32_t i) {
    i *= 4;
    if (i < guestmap::kTextSize) return guestmap::kTextBase + i;
    if ((i -= guestmap::kTextSize) < guestmap::kMem2Size) return guestmap::kMem2Base + i;
    return guestmap::kLockedCache + i - guestmap::kMem2Size;
}
inline bool copied() { return g_each && g_picture % g_each == 1 % g_each; }

inline bool own_stack(uint32_t a) { return a < g_stack && a >= ld32(g_thread + 0x308); }  // below what is in use
inline void found(uint32_t writer, uint32_t a, uint32_t before) {
    Found& f = g_found[writer];
    if (f.last != g_picture) f.last = g_picture, f.pictures++;
    if (!f.address) f.address = a, f.before = before, f.after = ld32(a), f.field = console::machine.video.fields, f.calls = g_calls[writer];
    f.words.insert(a);
}
inline void ends() {
    for (uint32_t i : g_written) {
        const Word& w = g_words[i];
        const uint32_t a = address(i);
        if (w.writer && ld32(a) != w.old && !own_stack(a)) found(w.writer, a, w.old);
    }
    g_sum += g_written.size(), g_most = std::max<uint64_t>(g_most, g_written.size());
    if (!copied()) return;
    for (uint32_t i = 0; i < kWords; i++) {
        const uint32_t a = address(i), before = ((const uint32_t*)g_copy)[i];
        if (before == *(const uint32_t*)ppc_ptr(a) || g_words[i].picture == g_picture) continue;
        found(i >> 10, a, __builtin_bswap32(before));
    }
}
inline void begins(Cpu* c) {
    g_picture++, g_written.clear(), g_thread = ld32(console::kCurrentThread), g_stack = c->r[1];
    if (!copied()) return;
    if (!g_copy) g_copy = (uint8_t*)malloc(kWords * 4ull);
    memcpy(g_copy, ppc_ptr(guestmap::kTextBase), guestmap::kTextSize);
    memcpy(g_copy + guestmap::kTextSize, ppc_ptr(guestmap::kMem2Base), guestmap::kMem2Size);
    memcpy(g_copy + guestmap::kTextSize + guestmap::kMem2Size, ppc_ptr(guestmap::kLockedCache), guestmap::kLockedCacheSize);
}

inline bool stores(const Cpu* c, uint32_t w, uint32_t& at, uint32_t& size) {
    const uint32_t op = w >> 26, a = w >> 16 & 31, x = w >> 1 & 0x3FF, base = a ? c->r[a] : 0;
    switch (op) {
    case 36: case 37: case 52: case 53: at = base + (int16_t)w, size = 4; return true;
    case 38: case 39: at = base + (int16_t)w, size = 1; return true;
    case 44: case 45: at = base + (int16_t)w, size = 2; return true;
    case 47: at = base + (int16_t)w, size = (32 - (w >> 21 & 31)) * 4; return true;
    case 54: case 55: at = base + (int16_t)w, size = 8; return true;
    case 60: case 61: at = base + ((int32_t)(w << 20) >> 20), size = 8; return true;
    case 4: case 31: break;
    default: return false;
    }
    at = base + c->r[w >> 11 & 31];
    if (op == 4) return size = 8, (x & 0x1F) == 7;
    switch (x) {
    case 151: case 183: case 150: case 662: case 663: case 695: case 983: size = 4; return true;
    case 215: case 247: size = 1; return true;
    case 407: case 439: case 918: size = 2; return true;
    case 727: case 759: size = 8; return true;
    case 725: at = base, size = (w >> 11 & 31) ? w >> 11 & 31 : 32; return true;
    case 661: size = c->xer_bc & 0x7F; return true;
    case 1014: at &= ~31u, size = 32; return true;
    }
    return false;
}

inline void before(Cpu* c, uint32_t w, uint32_t pc) {
    const uint32_t part = ld32(guestmap::kModBase + 0x110);  // rate.cpp, kPart
    if (part != g_part) {
        if (g_part) ends();
        g_part = part;
        if (part) begins(c);
    }
    uint32_t at, size;
    if (!part || !stores(c, w, at, size)) return;
    const bool others = console::interrupted() || ld32(console::kCurrentThread) != g_thread;
    for (uint32_t a = at & ~3u; a < at + size; a += 4) {
        const uint32_t i = index(a);
        if (i == ~0u) continue;
        Word& k = g_words[i];
        if (k.picture != g_picture) k = {ld32(a & ~guestmap::kUncached), pc, g_picture}, g_written.push_back(i);
        k.writer = others || !k.writer ? 0 : pc;
        if (others || own_stack(a) || g_calls.contains(pc)) continue;
        std::vector<uint32_t>& calls = g_calls[pc];
        calls.push_back(c->lr);
        for (uint32_t s = c->r[1], n = 0; n < 10 && index(s) != ~0u && index(s = ld32(s)) != ~0u; n++) calls.push_back(ld32(s + 4));
    }
}
inline void begin(const char* file, uint32_t each) {
    g_out = fopen(file, "w"), g_each = each;
    g_words = (Word*)calloc(kWords, sizeof(Word));
    if (!g_out || !g_words) fatal("cannot write %s", file);
    recomp::g_before_instruction = before;
}
inline void end() {
    if (!g_out) return;
    fprintf(g_out, "pictures %u, words written %.0f, at most %llu\n", g_picture, (double)g_sum / std::max(g_picture, 1u), (unsigned long long)g_most);
    for (const auto& [writer, f] : g_found) {
        fprintf(g_out, "%s %08X pictures %u words %zu field %u at %08X %08X %08X calls", writer < 0x100000 ? "none" : "by", writer < 0x100000 ? address(writer << 10) : writer, f.pictures, f.words.size(), f.field, f.address, f.before, f.after);
        for (uint32_t a : f.calls) fprintf(g_out, " %08X", a);
        fprintf(g_out, " words");
        uint32_t n = 0;
        for (uint32_t a : f.words) if (n++ < 12) fprintf(g_out, " %08X", a);
        fputc('\n', g_out);
    }
    fclose(g_out);
}

}  // namespace drawn_again
