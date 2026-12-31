#include "interpreter.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../crash_info.h"
#include "../guest_map.h"
#include "../runtime.h"
#include "decode.h"
#include "missed.h"
#include "recomp_table.h"

using Op = void (*)(Cpu* __restrict, uint32_t w, uint32_t addr);
extern "C" {
#define OP(name, function) void function(Cpu* __restrict, uint32_t, uint32_t);
#include "op_list.inc"
#undef OP
uint32_t ppcop_enter(Cpu* __restrict c, uint32_t size, uint32_t addr);
uint32_t ppcop_taken(Cpu* __restrict c, uint32_t w);
void ppcop_back(Cpu* __restrict c, uint32_t work);
void ppcop_call(Cpu* __restrict c);
}

namespace recomp {

bool g_interpret_all = false;
void (*g_before_instruction)(Cpu* c, uint32_t w, uint32_t pc) = nullptr;

namespace {

std::unordered_map<uint32_t, PpcFunc> g_natives;
std::unordered_map<uint32_t, Site> g_sites;
std::vector<bool> g_has_site;  // for each instruction, or empty

struct Instruction {
    Kind kind;
    Op op;
};

// by the bits that decode() looks at: the first six, and ten at the end
uint32_t index_of(uint32_t w) { return w >> 26 << 10 | (w >> 1 & 0x3FF); }

std::vector<Instruction> make_table() {
    const std::unordered_map<std::string_view, Op> ops = {
#define OP(name, function) {#name, function},
#include "op_list.inc"
#undef OP
    };
    std::vector<Instruction> table(1 << 16);
    for (uint32_t i = 0; i < table.size(); i++) {
        const Decoded d = decode(i >> 10 << 26 | 20 << 21 | (i & 0x3FF) << 1);
        table[i] = {d.kind, d.kind == Kind::Op ? ops.at(d.op) : ppcop_unimplemented};
    }
    return table;
}

// what is in the table of functions for `at`
PpcFunc function(uint32_t at) {
    const uint32_t offset = at - guestmap::kTextBase;
    return offset < guestmap::kTextSize ? g_ppc_text_table[offset / 4] : nullptr;
}

// the compiled code to go on with at `at`, or the native function that takes its place
PpcFunc compiled(uint32_t at) {
    if (!g_interpret_all) return function(at);
    const auto native = g_natives.find(at);
    return native == g_natives.end() ? nullptr : native->second;
}

void check(uint32_t to, uint32_t from) {
    if ((to & 3) || to - guestmap::kTextBase >= guestmap::kTextSize) fatal("the game jumps to %08X, where no code can be (from %08X)", to, from);
}

void call(Cpu* c, uint32_t to, uint32_t from) {
    if (const PpcFunc f = compiled(to)) return f(c);
    check(to, from);
    if (!g_interpret_all && note_function(to, from)) {
        static std::string all;
        char line[64];
        snprintf(line, sizeof line, "%08X from %08X", to, from);
        LOG("[recomp] no compiled code for the function at %s", line);
        crash_info::set("functions without compiled code", all += std::string(line) + "\n");
    }
    interpret(c, to);
}

}  // namespace

void set_natives(const std::vector<Native>& natives) {
    g_natives.clear();
    for (const Native& n : natives) if (!n.exact) g_natives[n.address] = n.run;
}

void set_sites(const std::vector<Site>& sites) {
    g_sites.clear();
    g_has_site.assign(sites.empty() ? 0 : guestmap::kTextSize / 4, false);
    for (const Site& s : sites) g_sites[s.address] = s, g_has_site[(s.address - guestmap::kTextBase) / 4] = true;
}

void interpret(Cpu* c, uint32_t pc) {
    static const std::vector<Instruction> table = make_table();
    bool again = false;
    uint32_t start = pc;
    if (const uint32_t where = ppcop_enter(c, 0, pc)) {
        if (where == 1) return;
        pc = where - 4;  // the call that returns there is made again: what it calls continues as well
        again = true;    // (its condition held the first time)
    }
    for (;;) {
        // compiled code checks again when it jumps or runs on into another function
        if (g_interpret_all && pc != start && function(pc)) {
            start = pc;
            if (ppcop_enter(c, 0, pc)) return;
        }
        if (!again && !g_has_site.empty() && g_has_site[(pc - guestmap::kTextBase) / 4]) {
            const Site& s = g_sites[pc];
            if (!s.when || ld32(s.when)) {
                c->pc = pc;
                s.run(c);
                if (s.to && !c->pc) {
                    pc = s.to;
                    continue;
                }
            }
        }
        const uint32_t w = ld32(pc);
        if (g_before_instruction) g_before_instruction(c, w, pc);
        const Instruction& i = table[index_of(w)];
        if (i.kind == Kind::Op || i.kind == Kind::Unhandled) {
            i.op(c, w, pc);
            pc += 4;
            continue;
        }
        const uint32_t from = pc;
        pc += 4;
        if (!std::exchange(again, false) && i.kind != Kind::Branch && !ppcop_taken(c, w)) continue;
        uint32_t to = 0;
        switch (i.kind) {
        case Kind::Branch: to = (uint32_t)((int32_t)(w << 6) >> 6 & ~3) + (w & 2 ? 0 : from); break;
        case Kind::BranchCond: to = (uint32_t)((int16_t)w & ~3) + (w & 2 ? 0 : from); break;
        case Kind::BranchLr:
            if (!(w & 1)) return;
            to = c->lr;
            break;
        default: to = c->ctr;
        }
        if (w & 1) {
            c->lr = pc;
            if (to == pc) continue;
            ppcop_call(c);
            call(c, to, from);
            continue;
        }
        if (to <= from && i.kind != Kind::BranchCtr) ppcop_back(c, (from - to) / 4 + 1);
        if (const PpcFunc f = compiled(to)) return f(c);
        check(to, from);
        pc = to;
    }
}

}  // namespace recomp

// calls and jumps of the compiled code to an address without a function
void ppc_dispatch(Cpu* c) { recomp::call(c, c->pc, c->lr - 4); }
