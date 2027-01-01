// LLVM IR emission for recompiled guest functions (see emit.h). Control flow follows
// tools/recomp/recomp.py's Ctx callbacks and ppc2c.py's branch translation.
#include "emit.h"

#include "../guest_map.h"

#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InlineAsm.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/MDBuilder.h>
#include <llvm/IR/Module.h>
#include <llvm/Linker/Linker.h>
#include <llvm/Support/MemoryBuffer.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <map>
#include <sstream>

#include "decode.h"
#include "locals.h"
#include "ppc.h"

namespace recomp {

bool Hooks::parse(const std::string& text, std::string& err) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        size_t b = line.find_first_not_of(" \t\r"), e = line.find_last_not_of(" \t\r");
        if (b == std::string::npos) continue;
        line = line.substr(b, e - b + 1);
        bool site = line[0] == '@';
        uint32_t a = (uint32_t)strtoul(line.c_str() + (site ? 1 : 0), nullptr, 16);
        if (!a) {
            err = "not a hook address: " + line;
            return false;
        }
        if (!site) functions.insert(a);
        else {
            Site& s = sites[a];
            char* rest = line.data() + 1;
            strtoul(rest, &rest, 16);
            s.to = (uint32_t)strtoul(rest, &rest, 16), s.when = (uint32_t)strtoul(rest, &rest, 16);
        }
    }
    return true;
}

namespace {

int32_t sext(uint32_t v, int bits) { return (int32_t)(v << (32 - bits)) >> (32 - bits); }

// whether the instruction can change that general register
bool may_write(uint32_t w, uint32_t reg) {
    if (decode(w).kind == Kind::Unhandled) return true;
    const uint32_t op = w >> 26, rd = (w >> 21) & 31, ra = (w >> 16) & 31;
    switch (op) {
    case 4: {
        const uint32_t xo6 = (w >> 1) & 63;
        return (xo6 == 38 || xo6 == 39) && ra == reg;
    }
    case 7: case 8: case 12: case 13: case 14: case 15:
    case 32: case 34: case 40: case 42:
        return rd == reg;
    case 33: case 35: case 41: case 43:
        return rd == reg || ra == reg;
    case 46:
        return reg >= rd;
    case 20: case 21: case 23: case 24: case 25: case 26: case 27: case 28: case 29:
    case 37: case 39: case 45: case 49: case 51: case 53: case 55: case 57: case 61:
        return ra == reg;
    case 31: {
        const uint32_t xo = (w >> 1) & 1023;
        if (xo == 533 || xo == 597) return true;
        switch (xo) {
        case 0: case 4: case 32: case 54: case 86: case 144: case 150: case 151: case 215: case 246:
        case 278: case 407: case 467: case 470: case 512: case 535:
        case 598: case 599: case 662: case 663: case 725: case 727:
        case 854: case 918: case 982: case 983: case 1014:
            return false;
        case 24: case 26: case 28: case 60: case 124: case 183: case 247: case 284:
        case 316: case 412: case 439: case 444: case 476: case 536: case 567:
        case 631: case 695: case 759: case 792: case 824: case 922: case 954:
            return ra == reg;
        case 55: case 119: case 311: case 375:
            return rd == reg || ra == reg;
        default:
            return rd == reg;
        }
    }
    default:
        return false;
    }
}

// the name of guest code at `a`
std::string sym(uint32_t a) {
    char b[9];
    snprintf(b, sizeof b, "%08X", a);
    return b;
}

std::string hex8(uint32_t v) {
    char b[9];
    snprintf(b, sizeof b, "%08X", v);
    return b;
}

std::string c_ident(const std::string& s) {
    std::string o = s;
    for (char& ch : o)
        if (!isalnum((unsigned char)ch) && ch != '_') ch = '_';
    return o;
}

class FunctionEmitter {
public:
    FunctionEmitter(llvm::Module& m, const Program& p, const Hooks& h, EmitStats& st)
        : M(m), C(m.getContext()), P(p), H(h), S(st), B(C) {
        ptrTy = llvm::PointerType::getUnqual(C);
        fnTy = llvm::FunctionType::get(llvm::Type::getVoidTy(C), {ptrTy}, false);
        i8 = llvm::Type::getInt8Ty(C);
        i32 = llvm::Type::getInt32Ty(C);
    }

    void emit(uint32_t start, bool copy = false) {
        cur = start;
        end = P.funcEnd(start);
        bool hooked = H.functions.count(start) != 0;
        if (hooked) {  // callers reach hook_X, which may call the game's code (f_X_orig)
            llvm::Function* w = guest("f_" + sym(start));
            auto* bb = llvm::BasicBlock::Create(C, "", w);
            B.SetInsertPoint(bb);
            B.CreateCall(external("hook_" + sym(start)), {w->getArg(0)});
            B.CreateRetVoid();
        }
        llvm::Function* fn = guest(hooked ? "f_" + sym(start) + "_orig" : "f_" + sym(start));
        // A function without calls gets its slow entry path (ppc_entry) in a copy of its own (f_X_s, the
        // whole function as below), reached by a tail call: the fast path then needs no stack frame for
        // the return address (the call in the rejoining slow path kept LLVM from shrink-wrapping it;
        // saving and restoring it was ~3% of the game thread on a Helio G85). A crash report cannot name
        // the copy, so a missed register access must not fault there: all its accesses are checked.
        if (leaf()) {
            llvm::Function* slow = llvm::Function::Create(fnTy, llvm::Function::InternalLinkage, fn->getName() + "_s", M);
            slow->addParamAttr(0, llvm::Attribute::NoAlias);
            isSlow = true;
            emit_function(slow, nullptr);
            isSlow = false;
            emit_function(fn, slow);
        } else {
            emit_function(fn, nullptr);
        }
        if (copy) fn->setLinkage(llvm::GlobalValue::AvailableExternallyLinkage);
        else S.functions++;
    }

private:
    // no calls (and no instruction hooks or traces, which call): see emit. Hooks that seldom run are left to the copy.
    bool leaf() const {
        static const bool on = !getenv("SUPERPAPERFLIP_RECOMP_LEAF_SPLIT") || atoi(getenv("SUPERPAPERFLIP_RECOMP_LEAF_SPLIT")) != 0;
        if (!on || (cur >= P.caveLo && cur < P.caveHi)) return false;
        for (uint32_t a = cur; a < end; a += 4) {
            if (const auto s = H.sites.find(a); s != H.sites.end() && !s->second.when) return false;
            Decoded d = decode(P.word(a));
            uint32_t w = P.word(a);
            if ((d.kind == Kind::Branch || d.kind == Kind::BranchCond || d.kind == Kind::BranchLr || d.kind == Kind::BranchCtr) && (w & 1))
                return false;
        }
        return true;
    }
    // the start-up code sets r2 and r13; thread switches, longjmp and the debugger's code load them
    bool writes(uint32_t reg) const {
        for (uint32_t a = cur; a < end; a += 4)
            if (!P.dataWords.count(a) && may_write(P.word(a), reg)) return true;
        return false;
    }
    // the function's code into F; fastTo: F only checks the entry flag and goes to that copy when it is
    // set (which has the slow path), instead of the slow path itself
    void emit_function(llvm::Function* fn, llvm::Function* fastTo) {
        F = fn;
        const uint32_t start = cur;
        if (start >= P.caveLo && start < P.caveHi) F->addFnAttr("superpaperflip-noeabi");
        for (auto [r, value] : {std::pair{2u, P.sda2}, std::pair{13u, P.sda}})
            if (value && !writes(r)) F->addFnAttr("superpaperflip-r" + std::to_string(r), std::to_string(value));
        c = F->getArg(0);
        auto* entry = llvm::BasicBlock::Create(C, "entry", F);  // first: the function's entry block
        collect_labels();
        B.SetInsertPoint(entry);
        // the ops work on the function's register copy; calls get the struct (locals.cpp)
        auto* copy = B.CreateAlloca(llvm::ArrayType::get(i8, sizeof(Cpu)), nullptr, kLocalCpuName);
        copy->setAlignment(llvm::Align(16));
        regs = copy;
        // the entry check (trace, preemption); its slow path may also say where to continue: at once
        // back to the caller, or after one of the function's calls (a save state's call chain is
        // rebuilt: the thread enters each function of the chain at its call, see threads.cpp)
        resumes.clear();
        llvm::Value* where = nullptr;
        llvm::BasicBlock* resume = nullptr;
        auto* body = llvm::BasicBlock::Create(C, "body", F);
        pipeCounted = 0;
        if (fastTo) {
            auto* slow = llvm::BasicBlock::Create(C, "slow", F);
            llvm::Value* flag = load32(offsetof(Cpu, preempt));  // as ppcop_enter
            std::set<uint32_t> words;
            for (auto s = H.sites.lower_bound(start); s != H.sites.end() && s->first < end; ++s)
                if (words.insert(s->second.when).second) flag = B.CreateOr(flag, word(s->second.when));
            B.CreateCondBr(B.CreateICmpNE(flag, B.getInt32(0)), slow, body, llvm::MDBuilder(C).createBranchWeights(1, 1 << 20));
            B.SetInsertPoint(slow);
            tail(fastTo);
        } else {
            where = B.CreateCall(M.getFunction("ppcop_enter"), {regs, B.getInt32(end - start), B.getInt32(start)});
            resume = llvm::BasicBlock::Create(C, "resume", F);
            // (rare: save states rebuilding a call chain, preemption; weighted so the resume switch is laid
            // out after the function's code instead of between its entry and body)
            B.CreateCondBr(B.CreateICmpNE(where, B.getInt32(0)), resume, body, llvm::MDBuilder(C).createBranchWeights(1, 1 << 20));
        }
        B.SetInsertPoint(body);
        for (uint32_t a = start; a < end; a += 4) {
            if (P.dataWords.count(a)) continue;
            auto it = blocks.find(a);
            if (it != blocks.end()) {
                if (!B.GetInsertBlock()->hasTerminator()) B.CreateBr(it->second);
                B.SetInsertPoint(it->second);
                if (loopHeads.count(a)) {
                    loop_barrier();
                }
                trace(a);
            } else if (a == start) {
                trace(a);
            } else if (B.GetInsertBlock()->hasTerminator()) {
                B.SetInsertPoint(llvm::BasicBlock::Create(C, "", F));  // unreachable code after a jump
            }
            if (const auto s = H.sites.find(a); s != H.sites.end() && !fastTo) site(a, s->second);
            instruction(a, P.word(a));
            if (!fastTo) S.instructions++;  // (a function split in two: counted once)
        }
        if (!B.GetInsertBlock()->hasTerminator()) {  // falls through into the next function
            if (std::binary_search(P.entries.begin(), P.entries.end(), end)) {  // (a code cave's data: no)
                std::string next = "f_" + sym(end) + (H.functions.count(end) ? "_orig" : "");
                tail(guest(next));
            } else {
                call_unimplemented(end, 0);
                B.CreateRetVoid();
            }
        }
        if (!resume) return;
        // where: 1 returns, a call's return address goes to that call (its callee continues the
        // chain); anything else is a chain that doesn't fit this function
        B.SetInsertPoint(resume);
        auto* ret = llvm::BasicBlock::Create(C, "", F);
        auto* bad = llvm::BasicBlock::Create(C, "", F);
        llvm::SwitchInst* sw = B.CreateSwitch(where, bad, (unsigned)resumes.size() + 1);
        sw->addCase(B.getInt32(1), ret);
        for (auto& [ra, bb] : resumes) sw->addCase(B.getInt32(ra), bb);
        B.SetInsertPoint(ret);
        B.CreateRetVoid();
        B.SetInsertPoint(bad);
        B.CreateCall(external("ppc_resume_failed"), {c});
        B.CreateRetVoid();
    }

    llvm::Module& M;
    llvm::LLVMContext& C;
    const Program& P;
    const Hooks& H;
    EmitStats& S;
    llvm::IRBuilder<> B;
    llvm::PointerType* ptrTy;
    llvm::FunctionType* fnTy;
    llvm::Type *i8, *i32;
    llvm::Function* F = nullptr;
    llvm::Value* c = nullptr;     // the Cpu struct: passed to calls
    llvm::Value* regs = nullptr;  // the registers the ops and branches use: the function's copy
    uint32_t cur = 0, end = 0;
    bool isSlow = false;  // the copy with the slow entry path (see emit)
    std::map<uint32_t, llvm::BasicBlock*> blocks;
    std::set<uint32_t> loopHeads;
    uint32_t pipeCounted = 0;  // there is room for what the instructions before this one write to the pipe
    std::map<uint32_t, llvm::BasicBlock*> resumes;  // a call's return address -> the call (see emit)

    // ---- symbols
    llvm::Function* guest(const std::string& name) {
        llvm::Function* f = M.getFunction(name);
        if (!f) {
            f = llvm::Function::Create(fnTy, llvm::Function::ExternalLinkage, name, M);
            f->addParamAttr(0, llvm::Attribute::NoAlias);  // guest memory never aliases the register file
        }
        return f;
    }
    void trace(uint32_t a) {
        static const bool on = getenv("SUPERPAPERFLIP_PACK_TRACE") && atoi(getenv("SUPERPAPERFLIP_PACK_TRACE")) != 0;
        if (!on || a < P.caveLo || a >= P.caveHi) return;
        llvm::FunctionCallee f = M.getOrInsertFunction("superpaperflip_pack_trace", llvm::FunctionType::get(llvm::Type::getVoidTy(C), {ptrTy, i32}, false));
        B.CreateCall(f, {c, B.getInt32(a)});
    }
    llvm::Function* external(const std::string& name) {
        llvm::Function* f = M.getFunction(name);
        return f ? f : llvm::Function::Create(fnTy, llvm::Function::ExternalLinkage, name, M);
    }
    std::string import_name(uint32_t slot) { return import_symbol(P.imports.at(slot)); }

    // ---- Cpu fields
    llvm::Value* field(size_t off) { return B.CreateConstInBoundsGEP1_64(i8, regs, off); }
    llvm::Value* load32(size_t off) { return B.CreateLoad(i32, field(off)); }
    void store32(size_t off, llvm::Value* v) { B.CreateStore(v, field(off)); }
    void store32(size_t off, uint32_t v) { store32(off, B.getInt32(v)); }

    llvm::Value* word(uint32_t at) { return B.CreateCall(M.getFunction("ppcop_word"), {B.getInt32(at)}); }
    void site(uint32_t a, const Hooks::Site& s) {
        auto* next = s.to || s.when ? llvm::BasicBlock::Create(C, "", F) : nullptr;
        if (s.when) {
            auto* runs = llvm::BasicBlock::Create(C, "", F);
            B.CreateCondBr(B.CreateICmpNE(word(s.when), B.getInt32(0)), runs, next, llvm::MDBuilder(C).createBranchWeights(1, 1 << 20));
            B.SetInsertPoint(runs);
        }
        if (s.to) store32(offsetof(Cpu, pc), a);
        B.CreateCall(external("site_" + sym(a)), {c});
        if (!next) return;
        if (s.to) B.CreateCondBr(B.CreateICmpEQ(load32(offsetof(Cpu, pc)), B.getInt32(0)), blocks.at(s.to), next);
        else B.CreateBr(next);
        B.SetInsertPoint(next);
    }

    // ---- calls
    void call_op(const char* name, uint32_t w, uint32_t addr) {
        llvm::Function* f = M.getFunction(std::string("ppcop_") + name);
        B.CreateCall(f, {regs, B.getInt32(w), B.getInt32(addr)});
    }
    void call_unimplemented(uint32_t addr, uint32_t w) { call_op("unimplemented", w, addr); }
    void tail(llvm::Function* f) {
        llvm::CallInst* ci = B.CreateCall(f, {c});
        ci->setTailCallKind(llvm::CallInst::TCK_MustTail);
        if (isSlow || P.noted.hardware.count(cur)) ci->setIsNoInline();  // see call()
        B.CreateRetVoid();
    }
    // an indirect call or jump to `pc`: game code is looked up in g_ppc_text_table right here (one
    // range check and load); anything else, or an address without a function, goes through
    // ppc_dispatch (interpreter.cpp), which reads the address from the Cpu
    void dispatch(llvm::Value* pc, bool isTail) {
        llvm::Function* d = external("ppc_dispatch");
        llvm::Value* off = B.CreateSub(pc, B.getInt32(guestmap::kTextBase));
        llvm::Value* inText = B.CreateICmpULT(off, B.getInt32(guestmap::kTextSize));
        llvm::Value* idx = B.CreateSelect(inText, B.CreateLShr(off, 2), B.getInt32(0));
        llvm::GlobalVariable* table = M.getGlobalVariable("g_ppc_text_table");
        if (!table)
            table = new llvm::GlobalVariable(M, ptrTy, false, llvm::GlobalValue::ExternalLinkage, nullptr, "g_ppc_text_table");
        llvm::LoadInst* base = B.CreateLoad(ptrTy, table);
        base->setMetadata(llvm::LLVMContext::MD_invariant_load, llvm::MDNode::get(C, {}));
        llvm::Value* fn = B.CreateLoad(ptrTy, B.CreateInBoundsGEP(ptrTy, base, B.CreateZExt(idx, B.getInt64Ty())));
        llvm::Value* found = B.CreateAnd(inText, B.CreateICmpNE(fn, llvm::ConstantPointerNull::get(ptrTy)));
        auto* fast = llvm::BasicBlock::Create(C, "", F);
        auto* slow = llvm::BasicBlock::Create(C, "", F);
        auto* after = isTail ? nullptr : llvm::BasicBlock::Create(C, "", F);
        B.CreateCondBr(found, fast, slow, llvm::MDBuilder(C).createBranchWeights(1 << 20, 1));
        const auto to = [&](llvm::BasicBlock* bb, llvm::Value* target) {
            B.SetInsertPoint(bb);
            if (target == d) store32(offsetof(Cpu, pc), pc);
            llvm::CallInst* ci = B.CreateCall(fnTy, target, {c});
            if (isTail) {
                ci->setTailCallKind(llvm::CallInst::TCK_MustTail);
                B.CreateRetVoid();
            } else {
                B.CreateBr(after);
            }
        };
        to(fast, fn);
        to(slow, d);
        if (after) B.SetInsertPoint(after);
    }
    // the work of a jump or call, as the interpreter counts it (interpreter.cpp)
    void jump_work(uint32_t addr, uint32_t tgt) {
        if (tgt <= addr) B.CreateCall(M.getFunction("ppcop_back"), {regs, B.getInt32((addr - tgt) / 4 + 1)});
    }
    void call_work() { B.CreateCall(M.getFunction("ppcop_call"), {regs}); }
    void loop_barrier() {
        // a loop may wait for what an interrupt handler or a host thread stores: memory is read again every time
        auto* asmTy = llvm::FunctionType::get(llvm::Type::getVoidTy(C), false);
        B.CreateCall(llvm::InlineAsm::get(asmTy, "", "~{memory}", true));
    }


    // ---- labels: branch targets inside the function and jump table entries
    void collect_labels() {
        blocks.clear();
        loopHeads.clear();
        for (uint32_t a = cur; a < end; a += 4) {
            if (const auto s = H.sites.find(a); s != H.sites.end() && s->second.to) label(s->second.to);
            uint32_t w = P.word(a), op = w >> 26;
            uint32_t t = 0xFFFFFFFFu;
            if (op == 18 && !(w & 1) && !P.importCalls.count(a)) t = (uint32_t)sext(w & 0x03FFFFFC, 26) + (w & 2 ? 0 : a);
            if (op == 16 && !(w & 1)) t = (uint32_t)sext(w & 0xFFFC, 16) + (w & 2 ? 0 : a);
            if (t >= cur && t < end && !P.dataWords.count(t)) {
                label(t);
                if (t <= a) loopHeads.insert(t);
            }
            if (op == 19 && ((w >> 1) & 0x3FF) == 528 && !(w & 1)) {  // bcctr: jump table?
                auto jt = P.jumpTables.find(a);
                if (jt != P.jumpTables.end())
                    for (uint32_t slot : jt->second.targets)
                        if (slot >= cur && slot < end) {
                            label(slot);
                            if (slot <= a) loopHeads.insert(slot);
                        }
            }
        }
    }
    void label(uint32_t a) {
        if (!blocks.count(a)) blocks[a] = llvm::BasicBlock::Create(C, "L_" + hex8(a), F);
    }

    // a call at `a` starts a block of its own: resuming at its return address enters the call again
    void resume_point(uint32_t a) {
        auto* bb = llvm::BasicBlock::Create(C, "R_" + hex8(a), F);
        B.CreateBr(bb);
        B.SetInsertPoint(bb);
        resumes[a + 4] = bb;
    }

    // ---- control flow (recomp.py's Ctx callbacks)
    void branch(uint32_t addr, uint32_t tgt) {
        auto ic = P.importCalls.find(addr);
        if (ic != P.importCalls.end()) return tail(external(import_name(ic->second)));
        if (P.undefCalls.count(addr)) {
            call_op("undefcall", 0, addr);
            B.CreateRetVoid();
            return;
        }
        if (P.dataWords.count(tgt)) return;
        if (tgt >= cur && tgt < end) {
            B.CreateBr(blocks.at(tgt));
            return;
        }
        if (std::binary_search(P.entries.begin(), P.entries.end(), tgt)) return tail(guest("f_" + sym(tgt)));
        dispatch(B.getInt32(tgt), true);
    }
    void call(uint32_t addr, uint32_t tgt) {
        auto ic = P.importCalls.find(addr);
        if (ic != P.importCalls.end()) {
            B.CreateCall(external(import_name(ic->second)), {c});
            return;
        }
        if (P.undefCalls.count(addr)) {
            call_op("undefcall", 0, addr);
            return;
        }
        if (tgt == addr + 4) {
            if ((P.word(addr) >> 26) == 18 && tgt == end) {
                if (std::binary_search(P.entries.begin(), P.entries.end(), tgt)) return tail(guest("f_" + sym(tgt)));
                return dispatch(B.getInt32(tgt), true);
            }
            return;
        }
        if (std::binary_search(P.entries.begin(), P.entries.end(), tgt)) {
            llvm::CallInst* ci = B.CreateCall(guest("f_" + sym(tgt)), {c});
            // a missed register was accessed here or in a function inlined here: the next report tells them apart
            if (P.noted.hardware.count(cur)) ci->setIsNoInline();
            return;
        }
        dispatch(B.getInt32(tgt), false);
    }
    void indirect_jump(uint32_t addr) {
        llvm::Value* ctr = load32(offsetof(Cpu, ctr));
        auto* fallback = llvm::BasicBlock::Create(C, "", F);
        auto jt = P.jumpTables.find(addr);
        std::vector<uint32_t> slots;
        if (jt != P.jumpTables.end())
            for (uint32_t slot : jt->second.targets)
                if (slot >= cur && slot < end) slots.push_back(slot);
        if (!slots.empty()) {
            llvm::SwitchInst* sw = B.CreateSwitch(ctr, fallback, (unsigned)slots.size());
            std::set<uint32_t> seen;
            for (uint32_t s : slots)
                if (seen.insert(s).second) sw->addCase(B.getInt32(s), blocks.at(s));
        } else {
            B.CreateBr(fallback);
        }
        B.SetInsertPoint(fallback);
        dispatch(ctr, true);
    }

    // whether a conditional branch is taken (nullptr: always); it may count CTR down
    llvm::Value* condition(uint32_t w) {
        if ((w >> 21 & 0x14) == 0x14) return nullptr;
        return B.CreateICmpNE(B.CreateCall(M.getFunction("ppcop_taken"), {regs, B.getInt32(w)}), B.getInt32(0));
    }
    // `body` runs if `cond` holds (always if null); code continues after it either way
    template <typename Body> void guarded(llvm::Value* cond, Body body) {
        if (!cond) {
            body();
            return;
        }
        auto* then = llvm::BasicBlock::Create(C, "", F);
        auto* after = llvm::BasicBlock::Create(C, "", F);
        B.CreateCondBr(cond, then, after);
        B.SetInsertPoint(then);
        body();
        if (!B.GetInsertBlock()->hasTerminator()) B.CreateBr(after);
        B.SetInsertPoint(after);
    }

    // lmw/stmw (function prologues and epilogues) as one lwz/stw per register: the same accesses, and
    // each register a constant (locals.cpp keeps them apart; the op's loop indexes the registers).
    // Not where lmw loads its own base register (an invalid form) or an offset leaves 16 bits.
    bool split_multiple(uint32_t w, uint32_t a) {
        uint32_t op = w >> 26, rd = (w >> 21) & 31, ra = (w >> 16) & 31;
        int32_t d = sext(w & 0xFFFF, 16);
        if (op != 46 && op != 47) return false;
        if (op == 46 && ra != 0 && ra >= rd) return false;
        if (d + 4 * (31 - (int32_t)rd) > 0x7FFF) return false;
        for (uint32_t r = rd; r < 32; r++) {
            uint32_t one = (op == 46 ? 32u : 36u) << 26 | r << 21 | ra << 16 | ((uint32_t)(d + 4 * (int32_t)(r - rd)) & 0xFFFF);
            call_op(op == 46 ? "lwz" : "stw", one, a);
        }
        return true;
    }

    // Before the first write to the pipe after a label or branch: room for all of them up to the next one.
    void pipe_room(uint32_t a) {
        if (a < pipeCounted) return;
        uint32_t bytes = 0;
        for (pipeCounted = a; pipeCounted < end; pipeCounted += 4) {
            if (pipeCounted != a && (blocks.count(pipeCounted) || H.sites.count(pipeCounted))) break;
            if (P.dataWords.count(pipeCounted) || decode(P.word(pipeCounted)).kind != Kind::Op) break;
            if (!to_pipe(pipeCounted)) continue;
            if (bytes + 8 > PPC_PIPE_SIZE / 4) break;
            bytes += 8;
        }
        call_op("pipe_room", bytes, a);
    }
    bool to_pipe(uint32_t a) const {
        const auto h = P.hardware.find(a);
        return h != P.hardware.end() && h->second.pipe() && P.word(a) >> 26 != 47 && has_op(decode(P.word(a)).op, "_pipe");
    }
    bool has_op(const char* op, const char* way) const { return M.getFunction(std::string("ppcop_") + op + way) != nullptr; }

    void instruction(uint32_t a, uint32_t w) {
        Decoded d = decode(w);
        switch (d.kind) {
        case Kind::Op: {
            auto ov = P.immOverride.find(a);  // relocated immediate of a data import
            if (ov != P.immOverride.end()) w = (w & 0xFFFF0000u) | ov->second;
            else if (to_pipe(a)) return pipe_room(a), call_op((std::string(d.op) + "_pipe").c_str(), w, a);
            else if ((P.hardware.count(a) || P.checked.count(cur) || isSlow) && has_op(d.op, "_checked")) return call_op((std::string(d.op) + "_checked").c_str(), w, a);
            else if (split_multiple(w, a)) return;
            call_op(d.op, w, a);
            return;
        }
        case Kind::Unhandled:
            if (F->hasExternalLinkage() || !F->getName().ends_with("_s")) S.unhandled++;
            call_unimplemented(a, w);
            return;
        case Kind::Branch: {
            uint32_t tgt = (uint32_t)sext(w & 0x03FFFFFC, 26) + (w & 2 ? 0 : a);
            if (w & 1) {
                if (tgt != a + 4) call_work();
                resume_point(a);
                store32(offsetof(Cpu, lr), a + 4);
                call(a, tgt);
            } else {
                jump_work(a, tgt);
                branch(a, tgt);
            }
            return;
        }
        case Kind::BranchCond: {
            uint32_t tgt = (uint32_t)sext(w & 0xFFFC, 16) + (w & 2 ? 0 : a);
            guarded(condition(w), [&] {
                if (w & 1) {
                    if (tgt != a + 4) call_work();
                    resume_point(a);
                    store32(offsetof(Cpu, lr), a + 4);
                    call(a, tgt);
                } else {
                    jump_work(a, tgt);
                    branch(a, tgt);
                }
            });
            return;
        }
        case Kind::BranchLr:
        case Kind::BranchCtr: {
            bool lr = d.kind == Kind::BranchLr;
            guarded(condition(w), [&] {
                if (w & 1) {  // blrl / bctrl: call through the register (resuming: set to the callee)
                    call_work();
                    resume_point(a);
                    llvm::Value* t = load32(lr ? offsetof(Cpu, lr) : offsetof(Cpu, ctr));
                    store32(offsetof(Cpu, lr), a + 4);
                    dispatch(t, false);
                } else if (lr) {
                    B.CreateRetVoid();
                } else {
                    indirect_jump(a);
                }
            });
            return;
        }
        }
    }
};

}  // namespace

std::string import_symbol(const Import& i) {
    std::string lib = i.lib;
    size_t rpl = lib.find(".rpl");
    if (rpl != std::string::npos) lib.erase(rpl, 4);
    return "imp_" + c_ident(lib) + "_" + c_ident(i.name);
}

// a function without calls that is small enough to take into every part that calls it, from however far
static bool is_tiny_leaf(const Program& prog, const Hooks& hooks, uint32_t f, uint32_t maxBytes) {
    const uint32_t end = prog.funcEnd(f);
    if (end - f > maxBytes) return false;
    for (uint32_t a = f; a < end; a += 4) {
        if (hooks.sites.count(a) || prog.importCalls.count(a) || prog.undefCalls.count(a)) return false;
        const Kind k = decode(prog.word(a)).kind;
        if ((k == Kind::Branch || k == Kind::BranchCond || k == Kind::BranchLr || k == Kind::BranchCtr) && (prog.word(a) & 1)) return false;
    }
    return true;
}

std::vector<uint32_t> inline_copies(const Program& prog, const Hooks& hooks, const std::vector<uint32_t>& functions) {
    constexpr uint32_t kMaxBytes = 128, kReach = 256 << 10;
    std::set<uint32_t> seen(functions.begin(), functions.end());
    std::vector<uint32_t> work = functions, copies;
    while (!work.empty()) {
        const uint32_t f = work.back(), end = prog.funcEnd(f);
        work.pop_back();
        for (uint32_t a = f; a < end; a += 4) {
            const uint32_t w = prog.word(a), op = w >> 26;
            if ((op != 18 && op != 16) || prog.importCalls.count(a) || prog.undefCalls.count(a) || prog.dataWords.count(a)) continue;
            const uint32_t t = (uint32_t)(op == 18 ? sext(w & 0x03FFFFFC, 26) : sext(w & 0xFFFC, 16)) + (w & 2 ? 0 : a);
            if (t >= f && t < end) continue;
            if (!std::binary_search(prog.entries.begin(), prog.entries.end(), t) || (t >= prog.caveLo && t < prog.caveHi)) continue;
            const bool near = t + kReach >= functions.front() && t <= functions.back() + kReach;
            if (near ? prog.funcEnd(t) - t > kMaxBytes : !is_tiny_leaf(prog, hooks, t, kMaxBytes)) continue;
            if (hooks.functions.count(t) || !seen.insert(t).second) continue;
            copies.push_back(t);
            work.push_back(t);
        }
    }
    std::sort(copies.begin(), copies.end());
    return copies;
}

std::unique_ptr<llvm::Module> emit_module(llvm::LLVMContext& ctx, const Program& prog, const Hooks& hooks,
                                          const std::vector<uint32_t>& functions, const std::string& opsBitcode,
                                          const std::string& name, EmitStats& stats, std::string& err) {
    auto buf = llvm::MemoryBuffer::getMemBuffer(llvm::StringRef(opsBitcode.data(), opsBitcode.size()), "ops.bc", false);
    auto ops = llvm::parseBitcodeFile(buf->getMemBufferRef(), ctx);
    if (!ops) {
        err = "cannot read the ops bitcode: " + llvm::toString(ops.takeError());
        return nullptr;
    }
    std::unique_ptr<llvm::Module> m = std::move(*ops);
    m->setModuleIdentifier(name);
    for (llvm::Function& f : *m) {
        if (f.isDeclaration()) continue;
        // the ops are inlined into every module; keep them out of the symbol table
        if (f.getName().starts_with("ppcop_")) f.setLinkage(llvm::GlobalValue::InternalLinkage);
        // all for this processor, the functions the ops call too: they keep the registers their callers use
        for (const char* a : {"target-cpu", "target-features", "tune-cpu"}) f.removeFnAttr(a);
    }
    FunctionEmitter fe(*m, prog, hooks, stats);
    for (uint32_t f : functions) fe.emit(f);
    const size_t instructions = stats.instructions, unhandled = stats.unhandled;
    for (uint32_t f : inline_copies(prog, hooks, functions)) fe.emit(f, true);
    stats.instructions = instructions, stats.unhandled = unhandled;
    // the slow entry copies (emit) after all the module's functions: rarely run, they stay out of the
    // way of the code that runs (functions are laid out in this order)
    std::vector<llvm::Function*> slow;
    for (llvm::Function& f : *m)
        if (f.hasInternalLinkage() && f.getName().starts_with("f_") && f.getName().ends_with("_s")) slow.push_back(&f);
    for (llvm::Function* f : slow) {
        f->removeFromParent();
        m->getFunctionList().push_back(f);
    }
    for (bool more = true; more;) {
        more = false;
        auto unused = [](llvm::GlobalValue& v) { return v.use_empty() && (v.isDeclaration() || v.hasLocalLinkage()); };
        for (llvm::Function& f : llvm::make_early_inc_range(*m))
            if (unused(f)) f.eraseFromParent(), more = true;
        for (llvm::GlobalVariable& g : llvm::make_early_inc_range(m->globals()))
            if (unused(g)) g.eraseFromParent(), more = true;
    }
    return m;
}

}  // namespace recomp
