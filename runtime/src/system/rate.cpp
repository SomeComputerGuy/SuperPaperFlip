// SPDX-License-Identifier: MPL-2.0
#include "rate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iterator>
#include <string_view>
#include <unordered_map>

#include "../guest_map.h"
#include "../runtime.h"
#include "clock.h"
#include "machine.h"

namespace rate {
namespace {

std::atomic<int> g_wanted{60};

// What has to be there again after a save state lies in the game's memory, in our part of it.
constexpr uint32_t kState = guestmap::kModBase + 0x100;
enum : uint32_t {
    kFast = kState,           // 120 steps a second
    kHalf = kState + 0x04,    // this step is the second half of a sixtieth: only what follows time and what is changed runs in it
    kPeriod = kState + 0x08,  // the sixtieth of the last step
    kInside = kState + 0x0C,  // the unit that runs whole now; 0: none
    kScales = kState + 0x10,  // the length of the last two steps, in sixtieths
    kDeltas = kState + 0x18,  // the same in ticks
    kEdges = kState + 0x20,   // the buttons pressed and released, and the repeated ones, of the step before
    kKept = kState + 0x30,    // what a unit finds changed, as it was: length of the step, ticks (2), buttons (3)
    kButtons = kState + 0x48, // the buttons are changed
    kRequests = kState + 0x4C,  // how many there are at kRequest
    kMoved = kState + 0x50,     // the player's part of this step has been: the length is that of this one
    kSecond = kState + 0x54,    // the step before this one was a second half
    kNpcs = kState + 0x58,      // the characters' lengths of the step are those of a whole one
    kChoices = kState + 0x60,   // what a whole step decided for its second half: the sixtieth, the choice
    kBetween = kState + 0x80,   // a matrix
};
// What the whole units asked to be drawn in their last step: unit, camera, mode, distance, function, its argument, part of the picture
constexpr uint32_t kRequest = guestmap::kModBase + 0x2000, kRequestSize = 0x20, kMostRequests = 0x800;
constexpr uint32_t kNpcWay = kRequest + kMostRequests * kRequestSize;  // of each character: the sixtieth, its way in the second half of it

// ---- the game's memory. The game's global values: a pointer at `globals`
struct Variables { uint32_t globals, scale, remotes, scissor, npcs, camera; } g_at;
struct Functions { uint32_t draw_request, camera; } g_call;
enum : uint32_t { kPerSecond = 0x04, kDelta = 0x108 };                           // steps a second; ticks of the last step
enum : uint32_t { kHeld = 0x6C, kPressed = 0x70, kReleased = 0x74 };             // of the first Remote
constexpr uint32_t kRepeated = 0x80000000;                                       // in kHeld
constexpr uint32_t kNpcSize = 0x748, kNpcSeconds = 0x444, kNpcTicks = 0x430;     // a character's own length of the step
uint32_t globals() { return ld32(g_at.globals); }

bool fast() { return ld32(kFast) != 0; }
bool half() { return ld32(kHalf) != 0; }

// The addresses that rate_places.inc lists for a use
enum List : uint8_t { kNone, kScript60, kObject60, kPlace, kLists = kPlace + 4 };
constexpr uint32_t kPlaceAt[] = {0x08, 0x14, 0x18, 0x2A0};  // kPlace + i: a drawing function whose argument has its place there
std::vector<uint32_t> g_lists[kLists];
bool listed(List list, uint32_t address) { return std::ranges::binary_search(g_lists[list], address); }

// ---- a unit that runs whole, in every second step: for it a step is a sixtieth, and the buttons of both halves count

void add_buttons() {
    const uint32_t remotes = ld32(g_at.remotes);
    if (ld32(kButtons) || !remotes) return;
    st32(kButtons, 1);
    const uint32_t held = ld32(remotes + kHeld), pressed = ld32(remotes + kPressed), released = ld32(remotes + kReleased);
    st32(kKept + 12, held), st32(kKept + 16, pressed), st32(kKept + 20, released);
    st32(remotes + kHeld, held | ld32(kEdges + 8)), st32(remotes + kPressed, pressed | ld32(kEdges)), st32(remotes + kReleased, released | ld32(kEdges + 4));
}
void take_buttons_back() {
    if (!ld32(kButtons)) return;
    st32(kButtons, 0);
    const uint32_t remotes = ld32(g_at.remotes);
    st32(remotes + kHeld, ld32(kKept + 12)), st32(remotes + kPressed, ld32(kKept + 16)), st32(remotes + kReleased, ld32(kKept + 20));
}

uint64_t ld_ticks(uint32_t at) { return (uint64_t)ld32(at) << 32 | ld32(at + 4); }
void st_ticks(uint32_t at, uint64_t v) { st32(at, (uint32_t)(v >> 32)), st32(at + 4, (uint32_t)v); }

void leave();
void enter(uint32_t unit) {
    if (ld32(kInside)) leave();
    st32(kInside, unit);
    // Since the last whole step; before the player's part of a step the length is still that of the one before.
    const bool second = ld32(kSecond);
    const float scale = ldf32(g_at.scale);
    stf32(kKept, scale);
    if (second) stf32(g_at.scale, scale + ldf32(ld32(kMoved) ? kScales : kScales + 4));
    const uint32_t g = globals();
    st_ticks(kKept + 4, ld_ticks(g + kDelta));
    if (second) st_ticks(g + kDelta, ld_ticks(g + kDelta) + ld_ticks(kDeltas));
    st32(g + kPerSecond, 60);
    add_buttons();
}
void leave() {
    if (!ld32(kInside)) return;
    st32(kInside, 0);
    stf32(g_at.scale, ldf32(kKept));
    const uint32_t g = globals();
    st_ticks(g + kDelta, ld_ticks(kKept + 4));
    st32(g + kPerSecond, 120);
    take_buttons_back();
}

// ---- What moves only in every second step is drawn moving 120 times a second all the same: in the step it moves halfway,
// in the next one the rest. That is what whole units draw, and what stood, moved and stood in the steps before.
// Only the picture: the game's own numbers stay, so this isn't in a save state.

using Matrix = std::array<float, 12>;  // 3 rows of 4
using Spot = std::array<float, 3>;
template <size_t kN> struct Seen {  // in the last step
    std::array<float, kN> at{};
    uint16_t moved[3] = {};  // which numbers did, in that step and in the two before
};
struct Drawing {
    uint32_t step = 0, asked = 0;          // the last one it was drawn in; the last sixtieth in which a whole unit asked for it
    std::vector<Seen<12>> now, before;     // its parts in the world, in the order they are drawn
    Seen<3> place;                         // of a character or object, whose parts move by themselves too
    Spot back{};                          // how far back it is drawn for that
};
struct Key {
    uint32_t camera, function, argument;
    bool operator==(const Key&) const = default;
};
struct Hash {
    size_t operator()(const Key& k) const { return (k.argument ^ k.function << 8 ^ k.camera) * 0x9E3779B97F4A7C15 >> 16; }
};
std::unordered_map<Key, Drawing, Hash> g_drawings;
Drawing* g_drawing = nullptr;  // is being drawn
uint32_t g_step = 0;
struct { uint32_t number; Matrix view, back; } g_camera;
constexpr uint32_t kView = 0x54, kNoCamera = ~0u;  // in a camera
constexpr float kFarthest = 40, kLeast = 0.005f;   // the way in a sixtieth: more is another place, less is none

Matrix ld_matrix(uint32_t at) {
    Matrix m;
    for (uint32_t i = 0; i < 12; i++) m[i] = ldf32(at + i * 4);
    return m;
}
Matrix product(const Matrix& a, const Matrix& b) {
    Matrix m;
    for (int r = 0; r < 12; r += 4)
        for (int c = 0; c < 4; c++) m[r + c] = a[r] * b[c] + a[r + 1] * b[4 + c] + a[r + 2] * b[8 + c] + (c == 3 ? a[r + 3] : 0);
    return m;
}
Matrix inverse_view(const Matrix& v) {  // it only turns and moves
    Matrix m;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) m[r * 4 + c] = v[c * 4 + r];
        m[r * 4 + 3] = -(v[r] * v[3] + v[4 + r] * v[7] + v[8 + r] * v[11]);
    }
    return m;
}
// Whether it is the same thing a step later: not another one, or put elsewhere
bool is_same(const Spot& a, const Spot& b) {
    float way = 0;
    for (int i = 0; i < 3; i++) way += (b[i] - a[i]) * (b[i] - a[i]);
    return way <= kFarthest * kFarthest;
}
bool is_same(const Matrix& a, const Matrix& b) {
    for (int c = 0; c < 3; c++) {
        float way = 0, size_a = 0, size_b = 0;
        for (int i = c; i < 12; i += 4) way += (b[i] - a[i]) * (b[i] - a[i]), size_a += a[i] * a[i], size_b += b[i] * b[i];
        if (!(way <= std::max(size_a, size_b) * 0.25f)) return false;
    }
    return is_same(Spot{a[3], a[7], a[11]}, Spot{b[3], b[7], b[11]});
}
// Which of its numbers are to be drawn halfway from where they were
template <size_t kN> uint32_t look(Seen<kN>& now, const Seen<kN>& before, bool whole_unit) {
    now.moved[0] = 0xFFFF, now.moved[1] = before.moved[0], now.moved[2] = before.moved[1];
    if (!is_same(before.at, now.at)) return 0;
    now.moved[0] = 0;
    for (size_t i = 0; i < kN; i++) now.moved[0] |= (std::fabs(now.at[i] - before.at[i]) > kLeast) << i;
    return now.moved[0] & ~now.moved[1] & (whole_unit ? ~0u : now.moved[2] & ~before.moved[2]);
}
void look_at_place(Drawing& d, uint32_t function, uint32_t argument, bool follows) {
    d.back = {};
    for (uint32_t i = 0; i < std::size(kPlaceAt); i++) {
        if (!listed(List(kPlace + i), function)) continue;
        Seen<3> now;
        for (uint32_t k = 0; k < 3; k++) now.at[k] = ldf32(argument + kPlaceAt[i] + k * 4);
        const uint32_t halfway = follows ? look(now, d.place, false) : 0;
        for (uint32_t k = 0; k < 3; k++) d.back[k] = halfway >> k & 1 ? (now.at[k] - d.place.at[k]) / 2 : 0;
        d.place = now;
        return;
    }
}
void drawing_begins(Cpu* c) {  // CTR is the function, r3 the camera, r4 its argument
    g_drawing = nullptr;
    if (!fast()) return;
    Drawing& d = g_drawings[{c->r[3], c->ctr, c->r[4]}];
    g_drawing = &d;
    g_camera.number = kNoCamera;
    if (d.step == g_step) return;
    const bool follows = d.step + 1 == g_step;
    look_at_place(d, c->ctr, c->r[4], follows);
    std::swap(d.before, d.now);
    if (!follows) d.before.clear();
    d.now.clear();
    d.step = g_step;
}
void drawing_ends(Cpu*) { g_drawing = nullptr; }
void draw_with(Cpu* c, const Matrix& m) {
    for (uint32_t i = 0; i < 12; i++) stf32(kBetween + i * 4, m[i]);
    c->r[3] = kBetween;
}
void matrix_loaded(Cpu* c) {  // r3
    if (!g_drawing) return;
    Drawing& d = *g_drawing;
    if (const uint32_t number = ld32(g_at.camera); number != g_camera.number) {
        Cpu call = *c;
        console::call_game(&call, g_call.camera);
        c->budget = call.budget, c->preempt = call.preempt;
        g_camera.number = number;
        g_camera.view = ld_matrix(call.r[3] + kView), g_camera.back = inverse_view(g_camera.view);
    }
    Matrix m = ld_matrix(c->r[3]);
    const size_t i = d.now.size();
    Seen<12>& now = d.now.emplace_back();
    now.at = product(g_camera.back, m);
    const uint32_t halfway = i < d.before.size() ? look(now, d.before[i], !half() && d.asked == ld32(kPeriod)) : 0;
    if (d.back != Spot{}) {
        const Matrix& v = g_camera.view;
        for (int r = 0; r < 12; r += 4) m[r + 3] -= v[r] * d.back[0] + v[r + 1] * d.back[1] + v[r + 2] * d.back[2];
        draw_with(c, m);
    } else if (halfway) {
        m = now.at;
        for (int k = 0; k < 12; k++)
            if (halfway >> k & 1) m[k] = (m[k] + d.before[i].at[k]) / 2;
        draw_with(c, product(g_camera.view, m));
    }
}

// In the second half its drawing is asked for again.
void repeat(Cpu* c, uint32_t unit) {
    const uint32_t n = ld32(kRequests);
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t r = kRequest + i * kRequestSize;
        if (ld32(r) != unit) continue;
        const Cpu before = *c;
        st32(g_at.scissor, ld32(r + 24));
        c->r[3] = ld32(r + 4), c->r[4] = ld32(r + 8), c->r[5] = ld32(r + 16), c->r[6] = ld32(r + 20);
        c->f[1].ps0 = ldf32(r + 12);
        console::call_game(c, g_call.draw_request);
        const int32_t budget = c->budget;
        const uint32_t preempt = c->preempt;
        *c = before;
        c->budget = budget, c->preempt = preempt;
    }
}
void drawing_asked(Cpu* c) {
    const uint32_t unit = ld32(kInside), n = ld32(kRequests);
    if (!unit || half() || n >= kMostRequests) return;
    const uint32_t r = kRequest + n * kRequestSize;
    st32(r, unit), st32(r + 4, c->r[3]), st32(r + 8, c->r[4]), stf32(r + 12, (float)c->f[1].ps0), st32(r + 16, c->r[5]), st32(r + 20, c->r[6]);
    st32(r + 24, ld32(g_at.scissor));
    st32(kRequests, n + 1);
    g_drawings[{c->r[3], c->r[5], c->r[6]}].asked = ld32(kPeriod);
}
void forget(uint32_t from, uint32_t size) {  // a unit, or what it draws, is gone
    for (uint32_t i = 0, n = ld32(kRequests); i < n; i++)
        if (const uint32_t r = kRequest + i * kRequestSize; ld32(r) - from < size || ld32(r + 20) - from < size) st32(r, 0);
}

// ---- the steps

void begin_step(Cpu*) {
    leave(), take_buttons_back();
    g_drawing = nullptr, g_step++;
    const uint32_t g = globals(), period = console::machine.video.fields / 2;
    st32(kSecond, half()), st32(kMoved, 0);
    st32(kHalf, fast() && period == ld32(kPeriod));
    st32(kPeriod, period);
    if (const bool wanted = g_wanted.load(std::memory_order_relaxed) == 120; wanted != fast() && !half()) {
        constexpr uint32_t kField = (uint32_t)(console::kTicksPerSecond * 1001 / 60'000);
        st32(kFast, wanted);
        st32(g + kPerSecond, wanted ? 120 : 60);
        console::machine.video.field_ticks = wanted ? (kField + 1) / 2 : kField + 1;
        stf32(kScales, 1), st_ticks(kDeltas, 0), st32(kEdges, 0), st32(kEdges + 4, 0), st32(kEdges + 8, 0);
    }
    if (!fast()) return;
    if (!half()) {
        st32(kRequests, 0);
        std::erase_if(g_drawings, [](const auto& d) { return g_step - d.second.step > 2; });
    }
    stf32(kScales + 4, ldf32(kScales)), stf32(kScales, ldf32(g_at.scale));
    const uint32_t remotes = ld32(g_at.remotes);
    st32(kEdges, ld32(remotes + kPressed)), st32(kEdges + 4, ld32(remotes + kReleased)), st32(kEdges + 8, ld32(remotes + kHeld) & kRepeated);
}
void end_step() {
    leave();
    if (fast()) st_ticks(kDeltas, ld_ticks(globals() + kDelta));
}
// The last part. The sound player counts by step, so it runs in whole ones, and all its fades and delays are in sixtieths.
void sounds(Cpu* c) {
    end_step();
    if (half()) c->pc = 0;
}

// A part of the step, at its call: it runs at 120
void part(Cpu*) { leave(), take_buttons_back(); }
// It runs whole.
void part60(Cpu* c) {
    part(c);
    if (!fast()) return;
    if (half()) repeat(c, c->pc), c->pc = 0;
    else enter(c->pc);
}
void player(Cpu* c) {
    part(c);
    st32(kMoved, 1);
}
// The scripts: what they wait for may be a button of either half, as most look for it 60 times a second.
void scripts(Cpu* c) {
    part(c);
    if (fast()) add_buttons();
}

// Calls through a pointer (CTR). r3 is the unit.
template <List kList, bool kWhole> void gate(Cpu* c) {
    if (!fast() || listed(kList, c->ctr) != kWhole) return;
    if (half()) repeat(c, c->r[3]), c->r[3] = 0, c->pc = 0;
    else enter(c->r[3]);
}
void npc_steps(bool longer) {
    const uint32_t npcs = ld32(g_at.npcs);
    if (!npcs) return;
    const uint32_t first = ld32(npcs + 8), n = ld32(npcs + 4);
    for (uint32_t npc = first; npc < first + n * kNpcSize; npc += kNpcSize) {
        stf32(npc + kNpcSeconds, ldf32(npc + kNpcSeconds) * (longer ? 2 : 0.5f));
        st_ticks(npc + kNpcTicks, longer ? ld_ticks(npc + kNpcTicks) << 1 : ld_ticks(npc + kNpcTicks) >> 1);
    }
}
// A script's function that keeps its own count: it begins in any step and is called again in whole ones. In its script it
// may move a character by that one's length of a step.
void gate_script(Cpu* c, bool begins) {
    if (!fast() || !listed(kScript60, c->ctr)) return;
    if (half() && !begins) return repeat(c, c->r[3]), c->r[3] = 0, c->pc = 0, void();
    enter(c->r[3]);
    if (ld32(kSecond)) st32(kNpcs, 1), npc_steps(true);
}
void script_begins(Cpu* c) { gate_script(c, true); }
void script_again(Cpu* c) { gate_script(c, false); }
void gate_end(Cpu* c) {
    if (!ld32(kInside)) return;
    if (ld32(kNpcs)) st32(kNpcs, 0), npc_steps(false);
    const bool buttons = ld32(kButtons);
    leave();
    if (buttons) add_buttons();
}
void deleted(Cpu* c) {  // an effect
    if (fast() && c->r[3]) forget(c->r[3], 1);
}
void freed(Cpu* c) {
    if (fast() && c->r[4]) forget(c->r[4], ld32(c->r[4] - 0x0C));
}
void freed_movable(Cpu* c) {
    if (fast() && c->r[3]) forget(ld32(c->r[3]), std::max(ld32(c->r[3] + 4), 1u));
}
void moved(Cpu* c) {
    if (fast()) forget(c->r[4], std::max(c->r[5], 1u));
}

// ---- single places

void skip(Cpu* c) {  // left out in the second half, up to the place's other address
    if (half()) c->pc = 0;
}
template <int kF> void halve(Cpu* c) {  // what is added in each step
    if (fast()) c->f[kF].ps0 = (float)(c->f[kF].ps0 * 0.5);
}
template <int kF> void share(Cpu* c) {  // of a distance that is covered in each step
    if (fast()) c->f[kF].ps0 = (float)(1 - std::sqrt(std::max(0.0, 1 - c->f[kF].ps0)));
}
template <int kF> void root(Cpu* c) {  // what a value is multiplied by in each step
    if (fast()) c->f[kF].ps0 = (float)std::sqrt(c->f[kF].ps0);
}
template <int kF> void twice(Cpu* c) {
    if (fast()) c->f[kF].ps0 = (float)(c->f[kF].ps0 * 2);
}
template <int kR> void twice_steps(Cpu* c) {  // a number of steps
    if (fast()) c->r[kR] *= 2;
}
template <int kF> void quarter(Cpu* c) {  // what a speed per step grows by in each step
    if (fast()) c->f[kF].ps0 = (float)(c->f[kF].ps0 * 0.25);
}
template <int kSum, int kF> void half_added(Cpu* c) {  // kSum + kF comes next
    if (fast()) c->f[kSum].ps0 = c->f[kSum].ps0 - c->f[kF].ps0 * 0.5;
}
template <int kSum, int kF> void half_subtracted(Cpu* c) {  // kSum - kF comes next
    if (fast()) c->f[kSum].ps0 = c->f[kSum].ps0 + c->f[kF].ps0 * 0.5;
}
// An animation of the map counts its time in whole milliseconds and drops the rest each time: only once a sixtieth.
void whole_milliseconds(Cpu* c) {
    const double ms = c->f[2].ps0 * (1000.0 / 60);
    if (half()) c->f[1].ps0 = (float)(c->f[1].ps0 + (ms - std::floor(ms)) * (60.0 / 1000));
}
void line_step(Cpu* c) {  // in place of the game's 0.5
    if (fast()) c->f[29].ps0 = 0.25, c->pc = 0;
}
template <int kF, int kShare> void share_of(Cpu* c) {  // the distance itself, as its share is kept for others
    if (const double part = c->f[kShare].ps0; fast()) c->f[kF].ps0 = (float)(c->f[kF].ps0 * (1 - std::sqrt(std::max(0.0, 1 - part))) / part);
}
template <int kTo, int kFrom> void held(Cpu* c) {  // a count that isn't changed in the second half
    if (half()) c->r[kTo] = c->r[kFrom], c->pc = 0;
}
// How many steps a button has been down, -1: it is up. For a comparison with one number a step between two sixtieths is none.
template <int kR, bool kExact> void in_sixtieths(Cpu* c) {
    int32_t& n = (int32_t&)c->r[kR];
    if (fast() && n > 0) n = kExact && n & 1 ? -1 : n / 2;
}
template <int kF> void round_by_half(Cpu* c) {  // made a whole number next: both halves together are what one step was
    if (half()) c->f[kF].ps0 = std::ceil(c->f[kF].ps0);
}
template <int kF> void longer_if_two(Cpu* c) {  // the time since the last whole step
    if (fast() && !half() && ld32(kSecond)) c->f[kF].ps0 = (float)(c->f[kF].ps0 * 2);
}
void keep_part_place(Cpu* c) {  // where a character's part was before the last two steps
    if (fast() && !half() && ld32(kSecond)) c->pc = 0;
}
// The way a character (r26) went in this step, to choose its picture and side by. Those that are moved in whole steps
// would stand in every second one, so a whole step looks at the way of both.
void npc_moved(Cpu* c) {
    if (!fast()) return;
    const uint32_t kept = kNpcWay + (c->r[26] - ld32(ld32(g_at.npcs) + 8)) / kNpcSize * 16, way = c->r[1] + 0x50, period = ld32(kPeriod);
    if (half()) {
        st32(kept, period), st32(kept + 4, ld32(way)), st32(kept + 8, ld32(way + 4)), st32(kept + 12, ld32(way + 8));
        c->pc = 0;
    } else if (ld32(kept) == period - 1)
        for (uint32_t i = 0; i < 12; i += 4) stf32(way + i, ldf32(way + i) + ldf32(kept + 4 + i));
}
template <int kR> void half_steps(Cpu* c) {  // a number of steps for the scripts, whose steps are sixtieths
    if (fast() && !ld32(kInside)) c->r[kR] /= 2;
}
template <int kR> void sixtieths(Cpu* c) {  // steps a second
    if (fast()) c->r[kR] = 60;
}
// The frame counter, for what is done once in a step and remembers when
template <int kR> void step_number(Cpu* c) {
    if (fast()) c->r[kR] = 0x80000000 | console::machine.video.fields;
}
template <int kF> void step_length(Cpu* c) {  // in place of the game's 1
    if (fast()) c->f[kF].ps0 = ldf32(g_at.scale);
}

template <int kSlot, int kA, int kB> void keep_choice(Cpu* c) {  // whether A > B, for both halves
    if (!fast()) return;
    const uint32_t kept = kChoices + kSlot * 8, period = ld32(kPeriod);
    const double a = c->f[kA].ps0;
    double& b = c->f[kB].ps0;
    if (half() && ld32(kept) == period) b = ld32(kept + 4) ? a - 1 : a + 1;
    else st32(kept, period), st32(kept + 4, a > b);
}
// The frame counter stays one of sixtieths: its readers take their time from its bits.
void count_retrace(Cpu* c) {
    if (fast() && console::machine.video.fields & 1) c->pc = 0;
}
void shaken(Cpu* c) {  // the answer of the step before, whose samples it was
    if (half()) c->r[3] = ld8(ld32(g_at.remotes) + 0x9DC0), c->pc = 0;
}

struct Place {
    PpcFunc run;   // nullptr: an address for a list or a variable
    int32_t to;    // how far it may go on, 0: it doesn't; the number of the list or variable
    uint32_t at[7];
};
enum Variable : int32_t { kGlobals = 100, kScale, kRemotes, kScissor, kNpcWork, kCameraNumber, kDrawRequest, kCamera };
#include "rate_places.inc"

}  // namespace

void want(int steps) { g_wanted.store(steps, std::memory_order_relaxed); }

bool find_sites(const recomp::Program& program, std::vector<recomp::Site>& sites, std::string& err) {
    const auto known = std::ranges::find_if(kPrograms, [&](const auto& p) { return p.hash == program.sha256; });
    if (known == std::end(kPrograms)) return err = "the places for 120 steps a second are not known in this program", false;
    const int disc = known->column;
    for (auto& list : g_lists) list.clear();
    uint32_t* const variables[] = {&g_at.globals, &g_at.scale, &g_at.remotes, &g_at.scissor, &g_at.npcs, &g_at.camera, &g_call.draw_request, &g_call.camera};
    for (const Place& p : kPlaces) {
        const uint32_t at = p.at[disc];
        if (!at) continue;
        if (p.run) sites.push_back({at, p.run, p.to ? at + p.to : 0});
        else if (p.to >= kGlobals) *variables[p.to - kGlobals] = at;
        else g_lists[p.to].push_back(at);
    }
    for (auto& list : g_lists) std::ranges::sort(list);
    std::ranges::sort(sites, {}, &recomp::Site::address);
    const auto twice = std::ranges::adjacent_find(sites, {}, &recomp::Site::address);
    if (twice != sites.end()) return err = "two changes at one place of the program", false;
    return true;
}

}  // namespace rate
