// SPDX-License-Identifier: MPL-2.0
#include "rooms.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "../art/bytes.h"
#include "../art/picture.h"
#include "../guest_map.h"
#include "../recomp/wii_program.h"

namespace hud {

namespace {

// ---- the game's script language: words of an operation and the number of its operands, then these

enum Op : uint16_t {
    kEndScript = 1, kEndEvt = 2, kDo = 5, kWhile = 6, kBreak = 7, kIfText = 12, kIfFloat = 18, kIfNumber = 24, kIfFlag = 30, kIfNotFlag = 31, kElse = 32, kEndIf = 33,
    kSwitch = 34, kSwitchI = 35, kCase = 36, kCaseElse = 42, kCaseOr = 43, kCaseAnd = 44, kCaseFlag = 45, kCaseEnd = 46, kCaseBetween = 47, kEndSwitch = 49,
    kSet = 50, kSetI = 51, kSetF = 52, kAdd = 53, kSub, kMul, kDiv, kMod, kAddF, kSubF, kMulF, kDivF, kSetRead = 62, kRead = 63, kRead4 = 66,
    kCall = 92, kRun = 93, kRunId = 94, kRunChild = 95, kInline = 108, kInlineId = 109, kEndInline = 110, kBrother = 111, kBrotherId = 112, kEndBrother = 113, kLast = 119
};
enum Relation : uint8_t { kEqual, kNotEqual, kLess, kMore, kLessOrEqual, kMoreOrEqual, kBits, kNoBits };  // kIfText, kIfFloat, kIfNumber and kCase begin with the first six

// Operands: numbers, and far below zero variables, numbers with a fraction and pointers
constexpr int32_t kStory = -170000000, kFlags = -130000000, kFlagsEnd = -120000000;
bool is_variable(int32_t v) { return v > -220000000 && v <= -20000000; }
bool is_fraction(int32_t v) { return v > -270000000 && v <= -220000000; }
bool is_pointer(int32_t v) { return v < -270000000; }
float number(int32_t v) { return is_fraction(v) ? (float)(v + 240000000) / 1024 : (float)v; }
int32_t fraction(float v) { return std::isfinite(v) && std::fabs(v) < 9000 ? (int32_t)(v * 1024) - 240000000 : 0; }

bool holds(Relation r, double a, double b) {
    switch (r) {
        case kEqual: return a == b;
        case kNotEqual: return a != b;
        case kLess: return a < b;
        case kMore: return a > b;
        case kLessOrEqual: return a <= b;
        case kMoreOrEqual: return a >= b;
        case kBits: return (int64_t)a & (int64_t)b;
        case kNoBits: return !((int64_t)a & (int64_t)b);
    }
    return false;
}

struct Step { uint16_t op; std::vector<int32_t> with; size_t next = 0; };  // next: the else, case or end that belongs to it
using Script = std::vector<Step>;

// Where a script is, and what is known then. All ways through it that are possible are followed together.
struct Path {
    std::bitset<kStorySteps> story;
    std::vector<When::Flag> flags;
    bool sure = true;
    enum { Goes, Left, Ended } state = Goes;  // Left: a loop
    bool missing = false;  // a way that may have been taken ended before
    std::map<int32_t, int32_t> variables;
    uint32_t reads = 0;
    bool goes() const { return state == Goes && story.any(); }
};

Path joined(Path a, const Path& b, const Path& before) {
    a.story |= b.story;
    std::erase_if(a.flags, [&](const When::Flag& f) { return std::ranges::find(b.flags, f) == b.flags.end(); });
    std::erase_if(a.variables, [&](const auto& v) { const auto i = b.variables.find(v.first); return i == b.variables.end() || i->second != v.second; });
    if (a.reads != b.reads) a.reads = 0;
    a.missing |= b.missing;
    a.sure = before.sure && !a.missing;
    return a;
}
// after two ways that exclude each other; tested: it is known when each is taken
Path after(const Path& a, const Path& b, const Path& before, bool tested) {
    if (a.goes() && b.goes()) return joined(a, b, before);
    Path p = a.goes() ? a : b;
    const Path& other = a.goes() ? b : a;
    if (!tested && (other.state == Path::Ended || other.missing)) p.missing = true;
    return p;
}

struct Call {
    enum What : uint8_t { Doors, Pipes, Lifts, Houses, Hidden, DoorSwitch, PipeSwitch, Leave, Put, Npc, NpcPlace, Template, Shops, OwnName } what;
    const char* function;
    Thing::Kind kind = Thing::Block;
    int8_t name = -1, place = -1, item = -1, type = -1, flag = -1;  // operands; flag -2: the last one
};
constexpr Call kCalls[] = {
    {Call::Doors, "evt_door_set_map_door_descs"}, {Call::Pipes, "evt_door_set_dokan_descs"}, {Call::Lifts, "evt_machi_set_elv_descs"}, {Call::Houses, "evt_door_set_door_descs"}, {Call::Hidden, "tippiHidden"},
    {Call::DoorSwitch, "evt_door_enable_disable_map_door_desc"}, {Call::PipeSwitch, "evt_door_enable_disable_dokan_desc"}, {Call::Leave, "evt_seq_mapchange"},
    {Call::Put, "evt_mobj_blk", Thing::Block, 1, 2, 5, 0, -2}, {Call::Put, "evt_mobj_thako", Thing::Chest, 1, 2, 7, -1, -2}, {Call::Put, "evt_mobj_zyo", Thing::Lock, 0, 2, 1, -1, -2},
    {Call::Put, "evt_mobj_save_blk", Thing::Save, 0, 1}, {Call::Put, "evt_mobj_eria_block", Thing::Star, 0, 1}, {Call::Put, "evt_mobj_sui", Thing::Switch, 1, 2, -1, 0, -2},
    {Call::Put, "evt_mobj_hip_kui", Thing::Peg, 1, 2, -1, -1, -2}, {Call::Put, "evt_mobj_hunmer_blk", Thing::Yellow, 1, 2, -1, -1, -2}, {Call::Put, "evt_mobj_jumpstand", Thing::Spring, 1, 2, -1, -1, -2},
    {Call::Put, "evt_mobj_jump_kumo", Thing::Cloud, 1, 2, -1, -1, -2}, {Call::Put, "evt_item_entry", Thing::Item, 0, 3, 1, -1, 8},
    {Call::Npc, "evt_npc_entry", Thing::Person, 0}, {Call::NpcPlace, "evt_npc_set_position", Thing::Person, 0, 1}, {Call::Template, "evt_npc_entry_from_template", Thing::Enemy, -1, 2, -1, 1},
    {Call::Shops, "evt_shop_set_defs"}, {Call::OwnName, "evt_sub_get_mapname"}};

constexpr int kMostRows = 64, kMostDeep = 8, kMostLater = 400;
constexpr uint32_t kMostSteps = 60000;  // for all the scripts of a room

}  // namespace

// ---- the program's data

struct Rooms::Scripts {
    const recomp::Program* program = nullptr;
    std::unordered_map<uint32_t, const Call*> calls;
    std::vector<std::string> names;
    struct Start { uint32_t script = 0, name = 0; std::string file; };
    std::unordered_map<std::string, Start> starts;
    std::array<uint32_t, 2> give{};  // evtSetValue, evtSetFloat
    mutable std::unordered_map<uint32_t, Script> scripts;  // empty: there is none
    mutable std::unordered_map<uint32_t, bool> writers;

    const uint8_t* at(uint32_t a, uint32_t size) const {
        auto s = std::upper_bound(program->sections.begin(), program->sections.end(), a, [](uint32_t v, const recomp::Section& x) { return v < x.addr; });
        if (s == program->sections.begin()) return nullptr;
        --s;
        return a - s->addr <= s->bytes.size() && size <= s->bytes.size() - (a - s->addr) ? s->bytes.data() + (a - s->addr) : nullptr;
    }
    uint32_t word(uint32_t a) const {
        const uint8_t* p = at(a, 4);
        return p ? (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3] : 0;
    }
    std::string text(uint32_t a) const {
        std::string s;
        for (const uint8_t* p; s.size() < 64 && (p = at(a + (uint32_t)s.size(), 1)) && *p;) s += (char)*p;
        return s;
    }
    std::string text_at(uint32_t a) const { return text(word(a)); }

    const Script& script(uint32_t from) const {
        const auto [i, fresh] = scripts.try_emplace(from);
        Script& s = i->second;
        if (!fresh || from & 3) return s;
        std::vector<size_t> open;  // what still waits for its next
        for (uint32_t a = from; s.size() < 9000;) {
            const uint32_t w = word(a), count = w >> 16, op = w & 0xFFFF;
            if (op < 1 || op > kLast || count > 40 || (op == kCall && (!count || !at(word(a + 4), 4))) || ((op == kEndScript || op == kEndEvt) && count)) break;
            Step step{(uint16_t)op, {}};
            for (uint32_t k = 0; k < count; k++) step.with.push_back((int32_t)word(a + 4 + 4 * k));
            const bool goes_on = op == kElse || (op >= kCase && op <= kCaseBetween), ends = op == kEndIf || op == kWhile || op == kEndSwitch || op == kEndInline || op == kEndBrother;
            const uint32_t needs = op == kCaseBetween || (op >= kIfText && op <= kIfNotFlag) || (op >= kSet && op <= kDivF) ? 2 : op == kDo || op == kSwitch || op == kSwitchI || (op >= kCase && op != kCaseElse && op <= kCaseFlag) || op == kSetRead || (op >= kRun && op <= kRunChild) ? 1 : 0;
            if (count < needs) break;
            if ((goes_on || ends) && !open.empty()) s[open.back()].next = s.size(), open.pop_back();
            if (goes_on || (op >= kIfText && op <= kIfNotFlag) || op == kDo || op == kSwitch || op == kSwitchI || op == kInline || op == kInlineId || op == kBrother || op == kBrotherId) open.push_back(s.size());
            s.push_back(std::move(step));
            a += 4 + 4 * count;
            if (op != kEndScript) continue;
            for (size_t o : open) s[o].next = s.size() - 1;
            return s;
        }
        return s.clear(), s;
    }

    // Does this function give something back to the script?
    bool writes(uint32_t function) const {
        const auto [i, fresh] = writers.try_emplace(function, false);
        if (!fresh) return i->second;
        for (uint32_t a = function, w; a < function + 0x1000 && (w = word(a)) && w != 0x4E800020; a += 4)  // to its return
            if (w >> 26 == 18 && w & 1 && std::ranges::find(give, a + ((int32_t)(w << 6) >> 6 & ~3)) != give.end()) return i->second = true;
        return false;
    }

    // The program's start gives each room its script: mapDataPtr(name)->script = ...
    void find_starts(uint32_t map_data) {
        for (const auto& area : program->areas) {
            std::array<uint32_t, 32> r{};
            uint32_t name = 0;
            for (uint32_t a = area.lo; a + 4 <= area.hi; a += 4) {
                const uint32_t w = area.words[(a - area.lo) / 4], op = w >> 26, d = w >> 21 & 31, s = w >> 16 & 31, low = w & 0xFFFF, base = s ? r[s] : 0;
                if (op == 15) r[d] = base + (low << 16);
                else if (op == 14) r[d] = base + (uint32_t)(int16_t)low;
                else if (op == 24) r[s] = r[d] | low;
                else if (op == 18 && w & 1) name = a + ((int32_t)(w << 6) >> 6 & ~3) == map_data ? r[3] : 0;
                else if (w >> 26 == 36 && low == 0x18 && s == 3 && name) {
                    if (const std::string n = text(name); !n.empty() && !script(r[d]).empty() && starts.try_emplace(n, Start{r[d], name, n}).second) names.push_back(n);
                    name = 0;
                }
            }
        }
    }
    // The table that mapDataPtr looks through: name and file
    void find_files(uint32_t map_data) {
        std::array<uint32_t, 32> r{};
        for (uint32_t a = map_data; a < map_data + 200; a += 4) {
            const uint32_t w = word(a), op = w >> 26, d = w >> 21 & 31, s = w >> 16 & 31;
            if (op == 15) r[d] = w << 16;
            if (op != 14 || !s || !r[s]) continue;
            uint32_t table = r[s] + (uint32_t)(int16_t)w;
            if (!starts.contains(text_at(word(table)))) continue;
            for (uint32_t e; (e = word(table)); table += 4) {
                const auto i = starts.find(text_at(e));
                if (i != starts.end()) i->second.file = text_at(e + 4);
            }
            return;
        }
    }

    // ---- a room's scripts, for all steps of the story at once
    struct Reader {
        const Scripts& all;
        Room& room;
        uint32_t own_name;
        Reader(const Scripts& scripts, Room& to, uint32_t name) : all(scripts), room(to), own_name(name) {}
        uint32_t steps = 0;
        struct Later { uint32_t script; Path path; };
        std::vector<Later> later;
        std::unordered_map<uint32_t, std::bitset<kStorySteps>> done;
        std::vector<uint32_t> running;
        struct Turned { std::string name; Way::Kind kind; Way::Switch by; };
        std::vector<Turned> turned;
        bool now = true;  // the player enters the room

        When when(const Path& p) const { return {p.story, p.flags, p.sure, !now}; }
        static std::optional<int32_t> value(int32_t v, const Path& p) {
            if (!is_variable(v)) return v;
            const auto i = p.variables.find(v);
            return i == p.variables.end() ? std::nullopt : std::optional(i->second);
        }
        std::string text(int32_t v, const Path& p) const {
            const auto is = value(v, p);
            return is && is_pointer(*is) ? all.text((uint32_t)*is) : "";
        }

        struct Split { Path yes, no; bool tested; };
        Split split(const Path& p, int32_t left, Relation r, int32_t right, bool texts = false) const {
            Split s{p, p, true};
            const auto a = value(left, p), b = value(right, p);
            if (left == kStory && b && !a) {
                for (size_t i = 0; i < kStorySteps; i++) (holds(r, (double)i, number(*b)) ? s.no : s.yes).story.reset(i);
                return s;
            }
            if (left >= kFlags && left < kFlagsEnd && b && (*b == 0 || *b == 1) && (r == kEqual || r == kNotEqual)) {
                const When::Flag f{(uint16_t)(left - kFlags), (*b == 1) == (r == kEqual)};
                const auto known = std::ranges::find(p.flags, f.number, &When::Flag::number);
                if (known == p.flags.end()) s.yes.flags.push_back(f), s.no.flags.push_back({f.number, !f.set});
                else (known->set == f.set ? s.no : s.yes).story.reset();
                return s;
            }
            if (a && b) {
                const bool pointers = is_pointer(*a) || is_pointer(*b);
                const bool is = texts || pointers ? (all.text((uint32_t)*a) == all.text((uint32_t)*b)) == (r != kNotEqual) : holds(r, number(*a), number(*b));
                (is ? s.no : s.yes).story.reset();
                return s;
            }
            s.tested = s.yes.sure = s.no.sure = false;
            if (r == kEqual && b && is_variable(left)) s.yes.variables[left] = *b;
            return s;
        }

        void run(const Script& s, size_t from, size_t to, Path& p, std::vector<Path>* loop) {
            for (size_t i = from; i < to && p.goes() && ++steps < kMostSteps; i++) {
                const Step& step = s[i];
                const auto& with = step.with;
                const uint16_t op = step.op;
                if (op >= kIfText && op <= kIfNotFlag) {
                    const Relation r = op >= kIfFlag ? (op == kIfFlag ? kBits : kNoBits) : (Relation)((op - kIfText) % 6);
                    Split w = split(p, with[0], r, with[1], op < kIfFloat);
                    const size_t other = step.next, end = s[other].op == kElse ? s[other].next : other;
                    run(s, i + 1, other, w.yes, loop);
                    if (end != other) run(s, other + 1, end, w.no, loop);
                    p = after(w.yes, w.no, p, w.tested), i = end;
                } else if (op == kSwitch || op == kSwitchI) {
                    i = choose(s, i, p, loop);
                } else if (op == kDo) {
                    repeat(s, i, p), i = step.next;
                } else if (op == kInline || op == kInlineId || op == kBrother || op == kBrotherId) {
                    Path own = p;
                    run(s, i + 1, step.next, own, nullptr), i = step.next;
                } else if (op == kBreak) {
                    if (loop) loop->push_back(p);
                    p.state = Path::Left;
                } else if (op == kEndEvt || op == kEndScript) {
                    p.state = Path::Ended;
                } else {
                    act(step, p);
                }
            }
        }

        // Which case comes first counts; those of kCaseOr go on into each other up to kCaseEnd.
        size_t choose(const Script& s, size_t at, Path& p, std::vector<Path>* loop) {
            const Path before = p;
            const int32_t what = s[at].with[0];
            Path rest = p, through = p, out = p;
            through.story.reset(), out.story.reset();
            bool all_tested = true;
            const auto finish = [&](const Path& way, bool tested) { out = out.story.none() && out.state == Path::Goes && !out.missing ? way : after(out, way, before, tested); };
            size_t c = s[at].next;
            for (; s[c].op >= kCase && s[c].op <= kCaseBetween; c = s[c].next) {
                const Step& now_case = s[c];
                const auto& with = now_case.with;
                if (now_case.op == kCaseEnd) {
                    if (through.story.any()) finish(through, all_tested), through.story.reset(), through.state = Path::Goes;
                    continue;
                }
                Split w{rest, rest, true};
                if (now_case.op == kCaseElse) w.no.story.reset();
                else if (now_case.op == kCaseBetween) {
                    w = split(rest, what, kMoreOrEqual, with[0]);
                    const Split upper = split(w.yes, what, kLessOrEqual, with[1]);
                    w.no = joined(w.no, upper.no, rest), w.yes = upper.yes, w.tested &= upper.tested;
                } else w = split(rest, what, now_case.op == kCaseFlag ? kBits : now_case.op >= kCaseOr ? kEqual : (Relation)(now_case.op - kCase), with[0]);
                all_tested &= w.tested;
                const bool goes_on = now_case.op == kCaseOr || now_case.op == kCaseAnd;
                if (goes_on) {
                    if (!through.goes()) through = w.yes;
                    else if (w.yes.goes()) through = joined(through, w.yes, w.tested ? before : w.yes);
                    run(s, c + 1, now_case.next, through, loop);
                } else {
                    run(s, c + 1, now_case.next, w.yes, loop);
                    if (w.yes.story.any()) finish(w.yes, w.tested);
                }
                rest = w.no;
            }
            if (through.story.any()) finish(through, all_tested);
            if (rest.story.any()) finish(rest, all_tested);
            p = out;
            return c;
        }

        void repeat(const Script& s, size_t at, Path& p) {
            const auto times = value(s[at].with[0], p);
            const size_t end = s[at].next;
            const bool reads = std::any_of(s.begin() + (long)at, s.begin() + (long)end, [](const Step& x) { return x.op >= kRead && x.op <= kRead4; });
            const int most = times && *times > 0 && *times <= 100 ? *times : reads ? 100 : 1;
            const Path before = p;
            std::vector<Path> left;
            for (int i = 0; i < most && p.goes(); i++) run(s, at + 1, end, p, &left);
            const bool ended = p.state == Path::Ended;
            for (const Path& l : left) p = p.goes() ? joined(p, l, before) : l;
            if (p.goes() && ended && !before.sure) p.missing = true;
        }

        void act(const Step& step, Path& p) {
            const auto& with = step.with;
            const uint16_t op = step.op;
            if (op >= kSet && op <= kSetF) return set(with[0], op == kSetI ? with[1] : value(with[1], p), p);
            if (op >= kAdd && op <= kDivF) {
                const auto a = value(with[0], p), b = value(with[1], p);
                return set(with[0], a && b && !is_pointer(*a) && !is_pointer(*b) ? calculated(op, *a, *b) : std::nullopt, p);
            }
            if (op == kSetRead) {
                const auto from = value(with[0], p);
                p.reads = from && is_pointer(*from) ? (uint32_t)*from : 0;
                return;
            }
            if (op >= kRead && op <= kRead4) {
                for (int32_t to : with) {
                    set(to, p.reads && all.at(p.reads, 4) ? value((int32_t)all.word(p.reads), p) : std::nullopt, p);
                    if (p.reads) p.reads += 4;
                }
                return;
            }
            if (op >= kRun && op <= kRunChild) {
                if (const auto script = value(with[0], p); script && is_pointer(*script)) follow((uint32_t)*script, p);
                if (op == kRunId && with.size() > 1) set(with[1], std::nullopt, p);
                return;
            }
            if (op == kCall) call(with, p);
        }

        static std::optional<int32_t> calculated(uint16_t op, int32_t a, int32_t b) {
            const float x = number(a), y = number(b);
            switch (op) {
                case kAdd: return is_fraction(a) ? fraction(x + y) : (int32_t)(x + y);
                case kSub: return is_fraction(a) ? fraction(x - y) : (int32_t)(x - y);
                case kMul: return is_fraction(a) ? fraction(x * y) : (int32_t)(x * y);
                case kDiv: return y ? std::optional(is_fraction(a) ? fraction(x / y) : (int32_t)(x / y)) : std::nullopt;
                case kMod: return (int32_t)y ? std::optional((int32_t)x % (int32_t)y) : std::nullopt;
                case kAddF: return fraction(x + y);
                case kSubF: return fraction(x - y);
                case kMulF: return fraction(x * y);
                case kDivF: return y ? std::optional(fraction(x / y)) : std::nullopt;
                default: return std::nullopt;
            }
        }

        static void set(int32_t to, std::optional<int32_t> v, Path& p) {
            if (to == kStory) {
                p.story.reset();
                if (v && *v >= 0 && *v < (int32_t)kStorySteps) p.story.set((size_t)*v);
                else p.story.set();
            } else if (to >= kFlags && to < kFlagsEnd) {
                const uint16_t n = (uint16_t)(to - kFlags);
                std::erase_if(p.flags, [&](const When::Flag& f) { return f.number == n; });
                if (v) p.flags.push_back({n, *v != 0});
            } else if (is_variable(to)) {
                if (v) p.variables[to] = *v;
                else p.variables.erase(to);
            }
        }

        // The room's own ones; what the whole game shares says nothing about it.
        bool ours(uint32_t script) const { return script >= guestmap::kModuleBase && !all.script(script).empty(); }

        void follow(uint32_t from, const Path& p) {
            if (!ours(from) || running.size() >= kMostDeep || std::ranges::find(running, from) != running.end()) return;
            running.push_back(from);
            const Script& s = all.script(from);
            Path own = p;
            run(s, 0, s.size(), own, nullptr);
            running.pop_back();
        }
        void follow_later(uint32_t from, const Path& p) {
            if (!ours(from) || later.size() >= kMostLater) return;
            auto& known = done[from];
            if ((p.story & ~known).none()) return;
            known |= p.story;
            later.push_back({from, p});
        }

        // ---- what the scripts do

        static void add(When& to, const When& w) {
            to.story |= w.story, to.sure |= w.sure, to.later &= w.later;
            std::erase_if(to.flags, [&](const When::Flag& f) { return std::ranges::find(w.flags, f) == w.flags.end(); });
        }
        void add(Way w) {
            for (Way& o : room.ways)
                if (o.kind == w.kind && o.row == w.row && o.name == w.name && o.room == w.room && o.door == w.door && o.shape[0] == w.shape[0] && o.shape[1] == w.shape[1]) return add(o.when, w.when);
            room.ways.push_back(std::move(w));
        }
        void add(Thing t) {
            for (Thing& o : room.things)
                if (o.kind == t.kind && o.name == t.name && o.type == t.type && o.item == t.item && o.placed == t.placed && !memcmp(o.place, t.place, sizeof t.place) && o.flag == t.flag) return add(o.when, t.when);
            room.things.push_back(std::move(t));
        }

        bool placed(const std::vector<int32_t>& with, size_t from, const Path& p, float (&to)[3]) const {
            if (from + 3 > with.size()) return false;
            for (size_t i = 0; i < 3; i++) {
                const auto v = value(with[from + i], p);
                if (!v || is_pointer(*v)) return false;
                to[i] = number(*v);
            }
            return true;
        }

        void npc_to(const std::string& name, const float (&to)[3], const When& w) {
            for (size_t i = room.things.size(); i--;) {
                Thing& t = room.things[i];
                if (t.kind != Thing::Person || t.name != name || (t.when.story & w.story).none()) continue;
                Thing there = t;
                memcpy(there.place, to, sizeof there.place), there.placed = true;
                if (!t.placed || ((t.when.story & ~w.story).none() && t.when.flags == w.flags && w.sure)) {
                    t = there;
                } else if (memcmp(t.place, to, sizeof t.place)) {
                    if (w.sure && w.flags == t.when.flags) t.when.story &= ~w.story;
                    there.when = w;
                    add(there);
                }
                return;
            }
        }

        void call(const std::vector<int32_t>& words, Path& p) {
            const auto known = all.calls.find((uint32_t)words[0]);
            const std::vector<int32_t> with(words.begin() + 1, words.end());
            const Call* const c = known == all.calls.end() ? nullptr : known->second;
            const auto given = [&](size_t i) { return i < with.size() ? value(with[i], p) : std::nullopt; };
            const uint32_t table = given(0) && is_pointer(*given(0)) ? (uint32_t)*given(0) : 0;
            const int rows = table && given(1) ? std::clamp(*given(1), 0, kMostRows) : 0;
            if (c) switch (c->what) {
                case Call::Doors: case Call::Pipes: case Call::Lifts: case Call::Houses: case Call::Hidden:
                    for (int i = 0; i < rows; i++) way(c->what, table, i, p);
                    break;
                case Call::DoorSwitch: case Call::PipeSwitch:
                    if (given(0)) turned.push_back({with.size() > 1 ? text(with[1], p) : "", c->what == Call::DoorSwitch ? Way::Door : Way::Pipe, {*given(0) != 0, when(p)}});
                    break;
                case Call::Leave: {
                    Way w{};
                    w.kind = Way::Script, w.room = with.empty() ? "" : text(with[0], p), w.door = with.size() > 1 ? text(with[1], p) : "", w.when = when(p);
                    if (all.starts.contains(w.room)) add(w);
                    break;
                }
                case Call::Put: case Call::Npc: case Call::Template: {
                    Thing t{};
                    t.kind = c->kind, t.name = c->name >= 0 && (size_t)c->name < with.size() ? text(with[(size_t)c->name], p) : "";
                    if (c->type >= 0) t.type = given((size_t)c->type).value_or(-1);
                    if (c->item >= 0) t.item = given((size_t)c->item) && !is_pointer(*given((size_t)c->item)) ? *given((size_t)c->item) : -1;
                    if (c->place >= 0) t.placed = placed(with, (size_t)c->place, p, t.place);
                    if (!t.placed) memset(t.place, 0, sizeof t.place);
                    const size_t flag = c->flag == -2 ? with.size() - 1 : (size_t)c->flag;
                    if (flag < with.size() && with[flag] >= kFlags && with[flag] < kFlagsEnd) t.flag = with[flag] - kFlags;
                    t.when = when(p);
                    add(t);
                    break;
                }
                case Call::NpcPlace: {
                    float to[3];
                    if (placed(with, 1, p, to)) npc_to(text(with[0], p), to, when(p));
                    break;
                }
                case Call::Shops:
                    for (int i = 0; i < rows; i++) {
                        Thing t{};
                        t.kind = Thing::Shop, t.name = all.text_at(table + 20 * (uint32_t)i + 4), t.type = (int)all.word(table + 20 * (uint32_t)i), t.when = when(p), add(t);
                    }
                    break;
                case Call::OwnName:
                    if (with.size() > 1) set(with[1], (int32_t)own_name, p);
                    return;
            }
            for (int32_t v : with) {
                if (const auto s = value(v, p); s && is_pointer(*s)) follow_later((uint32_t)*s, p);
            }
            if (!c && all.writes((uint32_t)words[0]))
                for (int32_t v : with)
                    if (is_variable(v)) p.variables.erase(v);
        }

        void way(Call::What what, uint32_t table, int row, const Path& p) {
            const auto name = [&](uint32_t at) { return all.text_at(at); };
            Way w{};
            w.when = when(p);
            switch (what) {
                case Call::Doors: {
                    const uint32_t e = table + 0x20 * (uint32_t)row;
                    w.kind = Way::Door, w.row = row, w.name = name(e + 4), w.other = name(e + 8), w.shape[0] = name(e + 0xC), w.shape[1] = name(e + 0x10), w.room = name(e + 0x14), w.door = name(e + 0x18);
                    if (w.name.empty()) w.name = w.other;
                    break;
                }
                case Call::Pipes: {
                    const uint32_t e = table + 0x20 * (uint32_t)row;
                    w.kind = Way::Pipe, w.row = row, w.direction = (int)all.word(e), w.name = name(e + 8), w.shape[0] = name(e + 0x10), w.shape[1] = name(e + 0x14), w.room = name(e + 0x18), w.door = name(e + 0x1C);
                    break;
                }
                case Call::Lifts: {
                    const uint32_t e = table + 0x2C * (uint32_t)row;
                    w.kind = Way::Lift, w.name = name(e + 4), w.shape[0] = name(e + 0x14), w.shape[1] = name(e + 0x18), w.room = name(e + 0x24), w.door = name(e + 0x28);
                    break;
                }
                case Call::Houses: {
                    const uint32_t e = table + 0x58 * (uint32_t)row;
                    w.kind = Way::House, w.name = name(e + 0xC), w.other = name(e + 0x2C), w.shape[0] = name(e + 0x30), w.shape[1] = name(e + 0x34), w.room = room.name;
                    follow_later(all.word(e + 0x40), p), follow_later(all.word(e + 0x50), p);
                    break;
                }
                default: {
                    const uint32_t e = table + 0x1C * (uint32_t)row;
                    w.kind = Way::Hidden, w.name = name(e + 4), w.other = name(e + 8);
                    follow_later(all.word(e + 0x10), p);
                    break;
                }
            }
            if (!w.name.empty() || !w.shape[0].empty()) add(w);
        }

        void read(uint32_t start) {
            Path p;
            p.story.set();
            follow(start, p);
            now = false;
            for (size_t i = 0; i < later.size() && steps < kMostSteps; i++) {
                const Later l = later[i];  // the list grows meanwhile
                follow(l.script, l.path);
            }
            for (Turned& t : turned)
                for (Way& w : room.ways)
                    if (w.kind == t.kind && (w.name == t.name || w.other == t.name)) w.switches.push_back(t.by);
        }
    };
};

Rooms::Rooms() : scripts_(std::make_unique<Scripts>()) {}
Rooms::~Rooms() = default;
const std::vector<std::string>& Rooms::names() const { return scripts_->names; }

bool Rooms::open(const recomp::Program& program, const console::Map& map, std::string& err) {
    *scripts_ = {};
    scripts_->program = &program;
    for (const Call& c : kCalls) {
        const auto i = map.find(c.function);
        if (i == map.end()) return err = std::string("the program's map has no ") + c.function, false;
        scripts_->calls[i->second] = &c;
    }
    const auto data = map.find("mapDataPtr"), value = map.find("evtSetValue"), fraction = map.find("evtSetFloat");
    if (data == map.end() || value == map.end() || fraction == map.end()) return err = "the program's map has no mapDataPtr, evtSetValue or evtSetFloat", false;
    scripts_->give = {value->second, fraction->second};
    scripts_->find_starts(data->second);
    if (scripts_->names.empty()) return err = "the program has no rooms", false;
    scripts_->find_files(data->second);
    return true;
}

bool Rooms::read(const std::string& name, Room& out) const {
    const auto i = scripts_->starts.find(name);
    if (i == scripts_->starts.end()) return false;
    out = {name, i->second.file, {}, {}};
    Scripts::Reader reader(*scripts_, out, i->second.name);
    reader.read(i->second.script);
    return true;
}

// ---- files

bool add_enemies(const std::vector<uint8_t>& setup, Room& room) {
    const art::Bytes file(setup);
    constexpr uint32_t kSizes[] = {0, 28, 96, 100, 104, 108, 112};  // of an entry, by version
    const uint32_t version = file.u16(0);
    if (version < 1 || version >= std::size(kSizes) || !file.has(4, 100, kSizes[version])) return false;
    for (uint32_t i = 0; i < 100; i++) {
        const uint32_t e = 4 + kSizes[version] * i;
        const int32_t which = (int32_t)file.u32(e + 12);
        if (which <= 0) continue;
        Thing t{};
        t.kind = Thing::Enemy, t.type = which;
        for (uint32_t k = 0; k < 3; k++) t.place[k] = file.f32(e + 4 * k);
        t.placed = true, t.when.story.set();
        room.things.push_back(t);
    }
    return true;
}

void Box::add(const float (&p)[3]) {
    const bool first = !there();
    for (int i = 0; i < 3; i++) low[i] = first ? p[i] : std::min(low[i], p[i]), high[i] = first ? p[i] : std::max(high[i], p[i]);
}

namespace {

struct Matrix {
    float m[3][4];
    Matrix operator*(const Matrix& b) const {
        Matrix r{};
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 4; j++) r.m[i][j] = m[i][0] * b.m[0][j] + m[i][1] * b.m[1][j] + m[i][2] * b.m[2][j] + (j == 3 ? m[i][3] : 0);
        return r;
    }
};
constexpr int kMostJoints = 20000;
constexpr size_t kMostTriangles = 100000;  // of a file; the largest one has 11502

// The file's things are joints; all offsets count from the end of its header.
struct Joints {
    art::Bytes data;
    std::vector<Shape>& out;
    const std::string& wanted;
    int count = 0;
    mutable size_t triangles = 0;
    mutable bool damaged = false;

    std::string text(uint32_t at) const { return at ? data.name(at, 64) : ""; }

    static Matrix turned(const float (&v)[9]) {  // scale, turn in degrees, move
        const float to = 3.14159265358979f / 180, cx = std::cos(v[3] * to), sx = std::sin(v[3] * to), cy = std::cos(v[4] * to), sy = std::sin(v[4] * to), cz = std::cos(v[5] * to), sz = std::sin(v[5] * to);
        return {{{cz * cy * v[0], (cz * sy * sx - sz * cx) * v[1], (cz * sy * cx + sz * sx) * v[2], v[6]}, {sz * cy * v[0], (sz * sy * sx + cz * cx) * v[1], (sz * sy * cx - cz * sx) * v[2], v[7]}, {-sy * v[0], cy * sx * v[1], cy * cx * v[2], v[8]}}};
    }

    void mesh(uint32_t at, const Matrix& m, std::vector<Triangle>& to) const {
        const bool packed = data.u8(at + 3);
        const uint32_t strips = data.u32(at + 4), each = 2 * (uint32_t)std::popcount(data.u32(at + 8)), vertices = data.u32(at + 0xC), places = data.u32(vertices) + 4, shift = data.u32(vertices + 0x44) & 15;
        if (!data.has(at + 0x10, strips, packed ? 8 : 4) || (strips && !each)) return void(damaged = true);
        const auto place = [&](uint32_t strip, uint32_t i, float (&p)[3]) {
            const uint32_t from = places + 6 * data.u16(strip + (packed ? 3 : 4) + each * i);
            float v[3];
            for (uint32_t k = 0; k < 3; k++) v[k] = (float)(int16_t)data.u16(from + 2 * k) / (float)(1 << shift);
            for (int r = 0; r < 3; r++) p[r] = m.m[r][0] * v[0] + m.m[r][1] * v[1] + m.m[r][2] * v[2] + m.m[r][3];
        };
        for (uint32_t s = 0; s < strips && !data.bad(); s++) {
            const uint32_t strip = data.u32(at + 0x10 + (packed ? 8 : 4) * s), n = packed ? data.u16(strip + 1) : data.u32(strip);
            if (!data.has(strip + (packed ? 3 : 4), n, each) || (triangles += n) > kMostTriangles) return void(damaged = true);
            for (uint32_t i = 0; i + 2 < n; i++) {
                Triangle t;
                place(strip, i, t.at[0]), place(strip, i + (i & 1 ? 2 : 1), t.at[1]), place(strip, i + (i & 1 ? 1 : 2), t.at[2]);
                to.push_back(t);
            }
        }
    }

    void joint(uint32_t at, const Matrix& above, int parent, bool inside, int deep) {
        for (; at && !data.bad() && ++count < kMostJoints && deep < 64; at = data.u32(at + 0x10)) {
            float v[9];
            for (uint32_t i = 0; i < 9; i++) v[i] = data.f32(at + 0x18 + 4 * i);
            const Matrix m = above * turned(v);
            const std::string name = text(data.u32(at));
            const bool in = inside || name == wanted;
            int own = parent;
            if (in) {
                const uint32_t mode = data.u32(at + 0x58), parts = data.u32(at + 0x5C);
                Shape s{name, parent, mode ? data.u32(mode + 8) : 0, mode ? data.u8(mode + 1) : (uint8_t)2, {}};
                if (!data.has(at + 0x60, parts, 8)) return;
                for (uint32_t i = 0; i < parts; i++)
                    if (const uint32_t mesh_at = data.u32(at + 0x64 + 8 * i)) mesh(mesh_at, m, s.triangles);
                own = (int)out.size();
                out.push_back(std::move(s));
            }
            joint(data.u32(at + 0xC), m, own, in, deep + 1);
        }
    }
};

}  // namespace

bool read_shapes(const std::string& name, const std::vector<uint8_t>& packed, std::vector<Shape>& out, std::string& err) {
    out.clear();
    wii::Bytes files;
    if (!wii::unpack_lz(packed, files, err)) return err = "the room's packed data is damaged", false;
    err = "the room's shapes are damaged";
    const art::Bytes file = art::packed_file(art::Bytes(files), "./dvd/map/" + name + "/map.dat");
    const uint32_t size = file.u32(4), chunks = 0x20 + size + 4 * file.u32(8), count = file.u32(12);
    if (!file.has(0x20, size) || !file.has(chunks, count, 8)) return false;
    for (uint32_t i = 0; i < count; i++) {
        if (file.name(chunks + 8 * count + file.u32(chunks + 8 * i + 4), 32) != "information") continue;
        const art::Bytes data = file.part(0x20, size);
        const uint32_t info = file.u32(chunks + 8 * i);
        const std::string tree = data.u32(info + 12) ? data.name(data.u32(info + 12), 64) : "";
        if (tree.empty()) return err.clear(), true;  // nothing to run into
        Joints joints{data, out, tree};
        joints.joint(data.u32(info + 4), {{{10, 0, 0, 0}, {0, 10, 0, 0}, {0, 0, 10, 0}}}, -1, false, 0);
        if (data.bad() || joints.damaged || joints.count >= kMostJoints) return false;
        return err.clear(), true;
    }
    return false;
}

void place(Room& room, const std::vector<Shape>& shapes) {
    std::unordered_map<std::string_view, size_t> by_name;
    for (size_t i = 0; i < shapes.size(); i++) by_name.try_emplace(shapes[i].name, i);
    const auto box = [&](const std::string& name) {
        Box b;
        const auto top = by_name.find(name);
        if (name.empty() || top == by_name.end()) return b;
        std::vector<bool> in(shapes.size());
        for (size_t i = top->second; i < shapes.size(); i++) {  // a shape comes after the one it belongs to
            in[i] = i == top->second || (shapes[i].parent >= 0 && in[(size_t)shapes[i].parent]);
            if (!in[i]) continue;
            for (const Triangle& t : shapes[i].triangles)
                for (const auto& corner : t.at) b.add(corner);
        }
        return b;
    };
    for (Way& w : room.ways)
        for (int i = 0; i < 2; i++) w.box[i] = box(w.shape[i]);
    std::erase_if(room.ways, [&](const Way& w) { return (w.kind == Way::Door || w.kind == Way::Pipe) && !by_name.contains(w.shape[0]) && !by_name.contains(w.shape[1]); });
}

}  // namespace hud
