// Finds the functions and jump tables of a program (Program::discover). Each function is followed from its
// start with what is known about its registers, so a table's address and the bounds check in front of a
// switch are found wherever they are. The entries of functions, strongest first: the entry point and those
// the loader names, the program's own function index, targets of calls, branches out of a function, code
// addresses in data and constants, and code nothing leads to. An entry of the last two kinds is weak: it
// goes again when another function turns out to run through it. The functions noted by earlier runs (missed.h)
// are entries as well, unless a jump table then no longer fits.
#include <algorithm>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>

#include "program.h"

namespace recomp {
namespace {

int32_t sext(uint32_t v, int bits) { return (int32_t)(v << (32 - bits)) >> (32 - bits); }

// where a b or bc goes, linking or not
std::optional<uint32_t> target_of(uint32_t a, uint32_t w) {
    if (w >> 26 == 18) return (uint32_t)sext(w & 0x03FFFFFC, 26) + (w & 2 ? 0 : a);
    if (w >> 26 == 16) return (uint32_t)sext(w & 0xFFFC, 16) + (w & 2 ? 0 : a);
    return std::nullopt;
}

// the next instruction is not reached from this one
bool ends(uint32_t w) {
    const uint32_t op = w >> 26, x = w >> 1 & 0x3FF;
    const bool always = !(w & 1) && (w & 0x02800000) == 0x02800000;
    if (op == 18) return !(w & 1);
    if (op == 16) return always;
    if (op == 19) return x == 50 || ((x == 16 || x == 528) && always);  // rfi; bclr, bcctr
    return false;
}

struct Value {
    enum Kind : uint8_t {
        Unknown,
        Constant,  // at
        Indexed,   // at plus an unknown number
        Entry,     // loaded from an address of the kind above: perhaps an entry of the table at `at`
        Hardware,  // the address of some hardware register
    } kind = Unknown;
    uint32_t at = 0;
    bool loaded = false;  // from a variable, which may hold something else at another time
    bool operator==(const Value&) const = default;
};
Value constant(uint32_t v, bool loaded = false) { return {Value::Constant, v, loaded}; }

// the parts of 0xCC000000 to 0xCDFFFFFF that hold registers
bool is_register(uint32_t v) { return v >> 16 == 0xCC00 || v >> 16 == 0xCC01 || v >> 16 == 0xCD00 || v >> 16 == 0xCD80; }
bool is_register(const Value& v) { return v.kind == Value::Hardware || (v.kind == Value::Constant && is_register(v.at)); }

struct Registers {
    Value r[32], ctr;
    uint32_t bound = 0;  // entries of the switch the last unsigned compare guards; 0: none
    // what is known on both ways into an instruction, and the larger bound; true when that changes something
    bool merge(const Registers& o) {
        bool less = false;
        const auto one = [&](Value& a, const Value& b) {
            if (a.kind == Value::Unknown || a == b) return;
            if (a.kind != b.kind || a.at != b.at) a = Value();
            else if (a.loaded) return;
            else a.loaded = true;
            less = true;
        };
        for (int i = 0; i < 32; i++) one(r[i], o.r[i]);
        one(ctr, o.ctr);
        if (bound && !o.bound) bound = 0, less = true;
        if (bound && o.bound > bound) bound = o.bound, less = true;
        return less;
    }
};

enum class Seed : uint8_t { Given, Index, Call, Tail, Pointer, Kept, Gap };
bool weak(Seed s) { return s == Seed::Pointer || s == Seed::Gap; }

struct Table {
    uint32_t base, bound;
    std::vector<uint32_t> targets;
};
struct Function {
    uint32_t hi = 0;  // walked up to here
    std::vector<uint32_t> seen;
    std::set<uint32_t> tails;
    std::map<uint32_t, Table> tables;  // by the bcctr
    std::set<uint32_t> indirect;
    std::map<uint32_t, Program::Hardware> hardware;
    std::map<uint32_t, uint32_t> passes;  // calls that get the address of a register -> the function, or 0
    std::set<uint32_t> loads;             // constant addresses of words it loads
    bool settled = true;                  // every way through it was followed to the end
};

// a set of code addresses
class Marks {
public:
    explicit Marks(const Program& p) {
        lo_ = p.caveLo < p.caveHi ? p.caveLo : 0xFFFFFFFF;
        uint32_t hi = p.caveHi;
        for (const Program::Area& x : p.areas) lo_ = std::min(lo_, x.lo), hi = std::max(hi, x.hi);
        bits_.resize(hi > lo_ ? (hi - lo_) / 4 : 0);
    }
    void clear() { bits_.assign(bits_.size(), false); }
    void insert(uint32_t a) { bits_[(a - lo_) / 4] = true; }
    bool count(uint32_t a) const { return bits_[(a - lo_) / 4]; }

private:
    uint32_t lo_;
    std::vector<bool> bits_;
};

class Finder {
public:
    Finder(Program& p, bool noted) : P(p), noted_(noted) {}
    bool run(std::string& err);

private:
    Program& P;
    const bool noted_;  // take the functions noted by earlier runs
    std::map<uint32_t, Seed> seeds;
    std::map<uint32_t, Function> functions;
    std::set<uint32_t> formed;  // code addresses made from constants
    uint32_t sda2 = 0, sda = 0;  // r2 and r13
    std::map<uint32_t, uint32_t> kept;  // variables that hold the address of a register

    bool is_code(uint32_t a) const { return !(a & 3) && P.inText(a) && (!P.inCave(a) || P.caveIsCode[(a - P.caveLo) >> 2]); }
    uint32_t word(uint32_t a) const { return is_code(a) ? P.word(a) : 0; }
    uint32_t area_end(uint32_t a) const {
        if (const Program::Area* x = P.area(a)) return x->hi;
        return P.caveHi;
    }
    bool inside_indexed(uint32_t a) const {
        auto it = P.functionIndex.lower_bound(a);
        return it != P.functionIndex.begin() && a < (--it)->second;
    }
    std::optional<uint32_t> data(uint32_t a) const {
        for (const Section& s : P.sections)
            if (a >= s.addr && a < s.end() && s.end() - a >= 4) {
                const uint8_t* b = &s.bytes[a - s.addr];
                return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
            }
        return std::nullopt;
    }
    void step(Registers& s, uint32_t a, uint32_t w, Function& f, bool again);
    Function walk(uint32_t start, uint32_t hi);
    void small_data();
};

void Finder::small_data() {
    // the start-up code: lis and ori of r2 and r13
    if (P.areas.empty()) return;
    const auto& w = P.areas[0].words;
    for (size_t i = 0; i + 1 < w.size(); i++)
        for (auto [r, to] : {std::pair{2u, &sda2}, std::pair{13u, &sda}})
            if (!*to && w[i] >> 16 == (0x3C00 | r << 5) && w[i + 1] >> 16 == (0x6000 | r << 5 | r)) *to = w[i] << 16 | (w[i + 1] & 0xFFFF);
}

// one instruction that is no branch
void Finder::step(Registers& s, uint32_t a, uint32_t w, Function& f, bool again) {
    const uint32_t op = w >> 26, d = w >> 21 & 31, ra = w >> 16 & 31, rb = w >> 11 & 31, im = w & 0xFFFF;
    const uint32_t simm = (uint32_t)sext(im, 16);
    const Value zero = constant(0), a0 = ra ? s.r[ra] : zero;
    const auto forms = [&](const Value& v) {
        if (v.kind == Value::Constant && is_code(v.at)) formed.insert(v.at);
    };
    const auto update = [&](uint32_t disp) { s.r[ra] = s.r[ra].kind == Value::Constant ? constant(s.r[ra].at + disp, s.r[ra].loaded) : Value(); };
    const auto access = [&](const Value& to) {
        const auto known = f.hardware.find(a);
        if (!is_register(to)) {
            if (known != f.hardware.end()) known->second.sure = false;
            return;
        }
        const uint32_t at = to.kind == Value::Constant ? to.at : 0;
        if (known == f.hardware.end()) f.hardware[a] = {at, at && !again && !to.loaded};
        else if (known->second.address != at || to.loaded) known->second = {known->second.address ? known->second.address : at, false};
    };
    if (op >= 32 && op != 58 && op != 59 && op < 62) {  // loads and stores
        Value to = a0;
        to.at += op < 56 ? simm : (uint32_t)sext(w & 0xFFF, 12);
        access(to);
        if (op == 36 && to.kind == Value::Constant && s.r[d].kind == Value::Constant && is_register(s.r[d].at)) kept.emplace(to.at, s.r[d].at);
        if (op == 32 && to.kind == Value::Constant) {
            f.loads.insert(to.at);
            const auto var = kept.find(to.at);
            const uint32_t v = var != kept.end() ? var->second : data(to.at).value_or(0);
            s.r[d] = is_register(v) ? constant(v, true) : Value();
            return;
        }
    }
    switch (op) {
    case 15:  // addis
        s.r[d] = a0.kind == Value::Constant ? constant(a0.at + (im << 16), a0.loaded) : a0.kind == Value::Hardware || is_register(im << 16) ? Value{Value::Hardware} : Value();
        return;
    case 14:  // addi
        if (a0.kind == Value::Hardware) {
            s.r[d] = a0;
            return;
        }
        s.r[d] = a0.kind == Value::Constant || a0.kind == Value::Indexed ? Value{a0.kind, a0.at + simm, a0.loaded} : Value();
        if (ra) forms(s.r[d]);
        return;
    case 24: {  // ori
        const Value v = s.r[d];
        s.r[ra] = v.kind == Value::Constant ? constant(v.at | im, v.loaded) : im ? Value() : v;
        if (im) forms(s.r[ra]);
        return;
    }
    case 25:  // oris
        s.r[ra] = s.r[d].kind == Value::Constant ? constant(s.r[d].at | im << 16, s.r[d].loaded) : Value();
        return;
    case 21:  // rlwinm
        if (s.r[d].kind == Value::Constant) {
            const uint32_t sh = rb, mb = w >> 6 & 31, me = w >> 1 & 31, v = s.r[d].at;
            const uint32_t from = 0xFFFFFFFFu >> mb, to = 0xFFFFFFFFu << (31 - me);
            s.r[ra] = constant((sh ? v << sh | v >> (32 - sh) : v) & (mb <= me ? from & to : from | to), s.r[d].loaded);
        } else {
            s.r[ra] = Value();
        }
        return;
    case 20: case 23: case 26: case 27: case 28: case 29:  // rlwimi, rlwnm, xori, xoris, andi., andis.
        s.r[ra] = Value();
        return;
    case 7: case 8: case 12: case 13:  // mulli, subfic, addic
        s.r[d] = Value();
        return;
    case 10:  // cmpli
        s.bound = im + 1;
        return;
    case 32:  // lwz
        s.r[d] = a0.kind == Value::Indexed ? Value{Value::Entry, a0.at + simm} : Value();
        return;
    case 34: case 40: case 42:  // lbz, lhz, lha
        s.r[d] = Value();
        return;
    case 33: case 35: case 41: case 43:  // with update
        s.r[d] = Value();
        update(simm);
        return;
    case 46:  // lmw
        for (uint32_t r = d; r < 32; r++) s.r[r] = Value();
        return;
    case 37: case 39: case 45: case 49: case 51: case 53: case 55:  // stores and float loads with update
        update(simm);
        return;
    case 57: case 61:  // psq_lu, psq_stu
        update((uint32_t)sext(w & 0xFFF, 12));
        return;
    case 4:
        if ((w >> 1 & 30) != 6) return;  // else psq_lx, psq_stx; 32: with update
        access(is_register(a0) || is_register(s.r[rb]) ? Value{Value::Hardware} : Value());
        if (w >> 6 & 1) s.r[ra] = Value();
        return;
    case 31: break;
    default: return;
    }
    const uint32_t x = w >> 1 & 0x3FF;
    switch (x) {
    case 23: case 87: case 279: case 343: case 55: case 119: case 311: case 375: case 534: case 790: case 535: case 567: case 599: case 631:
    case 151: case 215: case 407: case 183: case 247: case 439: case 662: case 918: case 663: case 695: case 727: case 759: case 983:
        access(is_register(a0) || is_register(s.r[rb]) ? Value{Value::Hardware} : Value());
    }
    switch (x) {
    case 23: {  // lwzx
        const Value a = ra && s.r[ra].kind == Value::Constant ? s.r[ra] : s.r[rb];
        s.r[d] = a.kind == Value::Constant ? Value{Value::Entry, a.at} : Value();
        return;
    }
    case 55: case 119: case 311: case 375:  // integer loads with update
        s.r[d] = Value();
        s.r[ra] = Value();
        return;
    case 183: case 247: case 439: case 567: case 631: case 695: case 759:  // stores and float loads with update
        s.r[ra] = Value();
        return;
    case 151: case 215: case 407: case 662: case 918: case 150: case 535: case 599: case 663: case 727: case 983:  // stores, float loads
    case 0: case 4: case 54: case 86: case 246: case 278: case 470: case 598: case 854: case 982: case 1014:  // cmp, tw, cache
    case 144: case 146: case 210: case 725: case 661:  // mtcrf, mtmsr, mtsr, stswi, stswx
        return;
    case 32:  // cmpl
        s.bound = 0;
        return;
    case 444:  // or
        s.r[ra] = d == rb ? s.r[d] : Value();
        return;
    case 24: case 26: case 28: case 60: case 124: case 284: case 316: case 412: case 476: case 536: case 792: case 824: case 922: case 954:
        s.r[ra] = Value();
        return;
    case 266: {  // add
        const Value a = s.r[ra], b = s.r[rb];
        const bool ka = a.kind == Value::Constant, kb = b.kind == Value::Constant;
        s.r[d] = ka && kb ? constant(a.at + b.at, a.loaded || b.loaded) : is_register(a) || is_register(b) ? Value{Value::Hardware} : ka || kb ? Value{Value::Indexed, ka ? a.at : b.at} : Value();
        return;
    }
    case 597:  // lswi
        for (uint32_t i = 0; i < (rb ? rb : 32); i += 4) s.r[(d + i / 4) & 31] = Value();
        return;
    case 467:  // mtspr
        if (ra == 9 && !rb) s.ctr = s.r[d];
        return;
    default:
        s.r[d] = Value();
        return;
    }
}

Function Finder::walk(uint32_t start, uint32_t hi) {
    Function f;
    f.hi = hi;
    struct Place {
        Registers in;
        unsigned rounds = 0;
    };
    constexpr unsigned kRounds = 12;
    std::unordered_map<uint32_t, Place> places;
    std::set<uint32_t> seen;
    Registers first;
    if (sda2) first.r[2] = constant(sda2);
    if (sda) first.r[13] = constant(sda);
    places[start].in = first;
    std::vector<uint32_t> work{start};
    const auto enter = [&](uint32_t a, const Registers& s) {
        const auto [it, made] = places.try_emplace(a, Place{s});
        if (!made && !it->second.in.merge(s)) return;
        if (it->second.rounds < kRounds) work.push_back(a);
        else f.settled = false;
    };
    while (!work.empty()) {
        uint32_t a = work.back();
        work.pop_back();
        Place& from = places[a];
        from.rounds++;
        Registers s = from.in;
        for (;;) {
            if (a < start || a >= hi) {
                f.tails.insert(a);
                break;
            }
            const bool again = !seen.insert(a).second;
            const uint32_t w = word(a), op = w >> 26, x = w >> 1 & 0x3FF;
            const auto to = target_of(a, w);
            bool splits = op == 16;
            const bool leaves = P.importCalls.count(a) || P.undefCalls.count(a);
            if (to && !(w & 1)) {
                if (leaves) {
                } else if (*to >= start && *to < hi) {
                    splits = true;
                    enter(*to, s);
                } else {
                    f.tails.insert(*to);
                }
            } else if (op == 19 && x == 528 && !(w & 1)) {
                f.tables.erase(a);
                f.indirect.erase(a);
                std::vector<uint32_t> targets;
                if (s.ctr.kind == Value::Entry)
                    while (!s.bound || targets.size() < s.bound) {
                        const auto v = data(s.ctr.at + 4 * (uint32_t)targets.size());
                        if (!v || (*v & 3) || *v < start || *v >= hi) break;
                        targets.push_back(*v);
                    }
                if (s.ctr.kind == Value::Entry && (s.bound || !targets.empty())) {
                    for (uint32_t t : targets) enter(t, s);
                    splits = !targets.empty();
                    f.tables[a] = {s.ctr.at, s.bound, std::move(targets)};
                } else {
                    f.indirect.insert(a);
                }
            } else if (op == 17 || (w & 1 && (to || (op == 19 && (x == 16 || x == 528))))) {  // a call
                for (int r = 3; r <= 10; r++)  // the upper half alone is a leftover
                    if (is_register(s.r[r]) && (s.r[r].kind == Value::Hardware || s.r[r].at & 0xFFFF)) f.passes[a] = to && is_code(*to) ? *to : 0;
                s.r[0] = s.ctr = Value();
                for (int r = 3; r < 13; r++) s.r[r] = Value();
                s.bound = 0;
            } else {
                step(s, a, w, f, again);
            }
            if (ends(w) || !w) break;
            a += 4;
            if (places.count(a)) {
                enter(a, s);
                break;
            }
            if (splits) places[a].in = s;
        }
    }
    f.seen.assign(seen.begin(), seen.end());
    return f;
}

bool Finder::run(std::string& err) {
    small_data();
    const auto seed = [&](uint32_t a, Seed kind) {
        if (is_code(a)) seeds.emplace(a, kind);
    };
    seed(P.entry, Seed::Given);
    for (uint32_t a : P.entries) seed(a, Seed::Given);
    if (P.patch)
        for (uint32_t a : P.patch->entries) seed(a, Seed::Given);
    for (auto& [a, end] : P.functionIndex) seed(a, Seed::Index);
    if (noted_)
        for (uint32_t a : P.noted.functions) seed(a, Seed::Given);
    P.found = Program::Found();
    P.for_each_word([&](uint32_t a, uint32_t w) {
        const auto to = target_of(a, w);
        if (!to || !(w & 1) || P.importCalls.count(a) || P.undefCalls.count(a)) return;
        if (is_code(*to)) seed(*to, Seed::Call);
        else P.found.callsToNothing++;
    });
    std::set<uint32_t> pointers;
    for (const Section& s : P.sections)
        if (!s.code && !s.relocated)
            for (uint32_t at = 0; at + 4 <= s.bytes.size(); at += 4)
                if (const uint32_t v = *data(s.addr + at); is_code(v)) pointers.insert(v);
    std::vector<uint32_t> relocated;
    for (uint32_t a : P.codePointers)
        if (is_code(a)) relocated.push_back(a);

    std::set<uint32_t> changed, tableTargets, dead;
    Marks covered(P);
    for (auto& [a, kind] : seeds) changed.insert(a);
    constexpr int kMaxRounds = 200;
    for (int round = 1;; round++) {
        if (round > kMaxRounds) return err = "the search for functions does not end", false;
        P.found.rounds = round;
        for (auto it = seeds.begin(); it != seeds.end(); ++it) {
            const uint32_t start = it->first;
            auto next = std::next(it);  // up to the next entry that is not weak
            while (next != seeds.end() && weak(next->second)) ++next;
            uint32_t hi = area_end(start);
            if (next != seeds.end()) hi = std::min(hi, next->first);
            if (auto x = P.functionIndex.find(start); x != P.functionIndex.end()) hi = std::min(hi, x->second);
            auto known = functions.find(start);
            if (known != functions.end() && known->second.hi == hi && !changed.count(start)) continue;
            functions[start] = walk(start, hi);
        }
        changed.clear();
        tableTargets.clear();
        for (auto& [a, f] : functions)
            for (auto& [at, t] : f.tables) tableTargets.insert(t.targets.begin(), t.targets.end());
        // weak entries another function runs through
        std::map<uint32_t, uint32_t> owner;
        {
            std::set<uint32_t> weakOnes;
            for (auto& [a, kind] : seeds)
                if (weak(kind)) weakOnes.insert(a);
            for (auto& [start, f] : functions)
                for (auto w = weakOnes.upper_bound(start); w != weakOnes.end() && *w < f.hi; ++w)
                    if (std::binary_search(f.seen.begin(), f.seen.end(), *w)) owner.emplace(*w, start);
        }
        for (auto& [a, start] : owner) {
            if (tableTargets.count(a) || seeds[a] == Seed::Gap) seeds.erase(a), functions.erase(a);
            else seeds[a] = Seed::Kept;  // reached by a branch and by a pointer: a function of its own
        }
        covered.clear();
        for (auto& [start, f] : functions)
            for (uint32_t a : f.seen) covered.insert(a);
        const auto inside = [&](auto it) {  // it goes on in code that a function around it runs through as well
            for (auto around = it; around != functions.begin();) {
                --around;
                const auto& a = around->second.seen;
                if (around->second.hi > it->first && std::any_of(it->second.seen.begin(), it->second.seen.end(), [&](uint32_t x) { return std::binary_search(a.begin(), a.end(), x); })) return true;
                if (!weak(seeds[around->first])) break;  // those before end here
            }
            return false;
        };
        std::map<uint32_t, Seed> more;
        bool dropped = false;
        for (auto it = functions.begin(); it != functions.end();) {
            std::vector<uint32_t> out;
            for (uint32_t t : it->second.tails)
                if (!seeds.count(t) && is_code(t)) out.push_back(t);
            if (seeds[it->first] == Seed::Gap && (std::any_of(out.begin(), out.end(), [&](uint32_t t) { return covered.count(t); }) || inside(it))) {
                dead.insert(it->first);  // code nothing leads to inside another function
                seeds.erase(it->first);
                it = functions.erase(it);
                dropped = true;  // what it covered counts once more in the next round
                continue;
            }
            for (uint32_t t : out) more.emplace(t, Seed::Tail);
            ++it;
        }
        if (more.empty()) {
            const auto starts = [&](uint32_t t) {  // it may start a function: what is before doesn't run into it
                const uint32_t before = is_code(t - 4) ? word(t - 4) : 0;
                return word(t) && (!before || ends(before));
            };
            for (const auto* from : {&pointers, &formed})
                for (uint32_t t : *from)
                    if (!seeds.count(t) && !tableTargets.count(t) && !covered.count(t) && starts(t) && !inside_indexed(t)) more.emplace(t, Seed::Pointer);
            for (uint32_t t : relocated)  // surely an address: a function also where others run into it
                if (word(t) && !seeds.count(t) && !tableTargets.count(t) && !inside_indexed(t)) more.emplace(t, Seed::Pointer);
        }
        if (more.empty()) {
            bool open = false;  // one new entry for each gap: its walk shows how far it goes
            P.for_each_word([&](uint32_t a, uint32_t w) {
                if (covered.count(a) || !is_code(a - 4)) open = false;
                if (covered.count(a) || open || !w || dead.count(a) || inside_indexed(a)) return;
                more.emplace(a, Seed::Gap);
                open = true;
            });
        }
        for (auto& [a, kind] : more)
            if (seeds.emplace(a, kind).second) changed.insert(a);
        if (changed.empty() && owner.empty() && !dropped) break;  // (an owner may end earlier now)
    }

    // functions walked before all variables with the address of a register were known
    for (size_t before = 0; before != kept.size();) {
        before = kept.size();
        for (auto& [start, f] : functions)
            if (std::any_of(f.loads.begin(), f.loads.end(), [&](uint32_t a) { return kept.count(a); })) f = walk(start, f.hi);
    }

    P.entries.clear();
    for (auto& [a, kind] : seeds) P.entries.push_back(a);
    P.hardware.clear();
    P.checked = P.noted.hardware;
    for (auto& [start, f] : functions) {
        for (auto& [a, h] : f.hardware) {
            const auto [it, made] = P.hardware.emplace(a, h);
            if (!f.settled || !h.sure || it->second.address != h.address) it->second.sure = false;
            if (!h.address) P.checked.insert(start);
        }
        P.found.registersPassed += f.passes.size();
        for (auto& [a, to] : f.passes)
            if (to) P.checked.insert(to);
        if (!f.settled && !f.hardware.empty()) P.checked.insert(start);
    }
    // functions may share code: what one of them doesn't know is not sure
    for (auto& [start, f] : functions)
        for (auto it = P.hardware.lower_bound(start); it != P.hardware.end() && it->first < f.hi; ++it)
            if (!f.hardware.count(it->first) && std::binary_search(f.seen.begin(), f.seen.end(), it->first)) it->second.sure = false;
    P.jumpTables.clear();
    for (auto& [start, f] : functions) {
        P.found.indirectJumps += f.indirect.size();
        for (auto& [at, t] : f.tables) {
            char text[128];
            if (t.targets.size() != t.bound) {
                snprintf(text, sizeof text, "the jump table at %08X (jump at %08X) has %zu entries instead of %u", t.base, at, t.targets.size(), t.bound);
                return err = text, false;
            }
            P.jumpTables[at] = {t.base, t.targets};
        }
    }
    P.dataWords.clear();
    P.for_each_word([&](uint32_t a, uint32_t) {
        if (!covered.count(a)) P.dataWords.insert(P.dataWords.end(), a);
    });
    return true;
}

}  // namespace

bool Program::discover(std::string& err) {
    const std::vector<uint32_t> given = entries;
    if (Finder(*this, true).run(err)) return true;
    if (noted.functions.empty()) return false;
    entries = given;  // the interpreter goes on running the noted ones
    return Finder(*this, false).run(err);
}

}  // namespace recomp
