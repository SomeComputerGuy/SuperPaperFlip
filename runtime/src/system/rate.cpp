// SPDX-License-Identifier: MPL-2.0
#include "rate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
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

std::atomic<uint32_t> g_wanted{1};  // steps in a sixtieth

// What has to be there again after a save state lies in the game's memory, in our part of it.
constexpr uint32_t kState = guestmap::kModBase + 0x100;
constexpr uint32_t kMostParts = 4;  // 240 steps a second
enum : uint32_t {
    kParts = kState,          // steps in a sixtieth; 0: one, as the game was made
    kLater = kState + 0x04,   // this step's number in its sixtieth. In those after the first runs only what follows time and what is changed
    kPeriod = kState + 0x08,  // the sixtieth of the last step
    kInside = kState + 0x0C,  // the unit that runs whole now; 0: none
    kScales = kState + 0x10,  // the length of the last steps, in sixtieths, the newest first (4)
    kDeltas = kState + 0x20,  // the same in ticks (3)
    kEdges = kState + 0x38,   // the buttons pressed and released, and the repeated ones, of the steps before (3 times 3)
    kKept = kState + 0x5C,    // what a unit finds changed, as it was: length of the step, ticks (2), buttons (3)
    kButtons = kState + 0x74,   // the buttons are changed
    kRequests = kState + 0x78,  // how many there are at kRequest
    kMoved = kState + 0x7C,     // the player's part of this step has been: the length is that of this one
    kSince = kState + 0x80,     // in the first step of a sixtieth: how many there were since the last such one
    kNpcs = kState + 0x84,      // how much longer the characters' lengths of the step are made; 0: they aren't
    kChoices = kState + 0x88,   // what the first step of a sixtieth decided for the others: the sixtieth, the choice
    kBetween = kState + 0xA0,   // a matrix
};
// What the whole units asked to be drawn in their last step: unit, camera, mode, distance, function, its argument, part of the picture
constexpr uint32_t kRequest = guestmap::kModBase + 0x2000, kRequestSize = 0x20, kMostRequests = 0x800;
constexpr uint32_t kNpcWay = kRequest + kMostRequests * kRequestSize;  // of each character: the sixtieth, its way in the later steps of it

// ---- the game's memory. The game's global values: a pointer at `globals`
struct Variables { uint32_t globals, scale, remotes, scissor, npcs, camera; } g_at;
struct Functions { uint32_t draw_request, camera; } g_call;
enum : uint32_t { kPerSecond = 0x04, kDelta = 0x108 };                           // steps a second; ticks of the last step
enum : uint32_t { kHeld = 0x6C, kPressed = 0x70, kReleased = 0x74 };             // of the first Remote
constexpr uint32_t kRepeated = 0x80000000;                                       // in kHeld
constexpr uint32_t kNpcSize = 0x748, kNpcSeconds = 0x444, kNpcTicks = 0x430;     // a character's own length of the step
uint32_t globals() { return ld32(g_at.globals); }

bool fast() { return ld32(kParts) != 0; }
bool later() { return ld32(kLater) != 0; }
// How many steps the first one of a sixtieth stands for in what runs only then
uint32_t steps_since() { return ld32(kSince) + 1; }

// The addresses that rate_places.inc lists for a use
enum List : uint8_t { kNone, kScript60, kObject60, kPlace, kLists = kPlace + 4 };
constexpr uint32_t kPlaceAt[] = {0x08, 0x14, 0x18, 0x2A0};  // kPlace + i: a drawing function whose argument has its place there
std::vector<uint32_t> g_lists[kLists];
bool listed(List list, uint32_t address) { return std::ranges::binary_search(g_lists[list], address); }

// ---- a unit that runs whole, in the first step of each sixtieth: for it a step is a sixtieth, and the buttons of all its steps count

void add_buttons() {
    const uint32_t remotes = ld32(g_at.remotes);
    if (ld32(kButtons) || !remotes) return;
    st32(kButtons, 1);
    const uint32_t held = ld32(remotes + kHeld), pressed = ld32(remotes + kPressed), released = ld32(remotes + kReleased);
    st32(kKept + 12, held), st32(kKept + 16, pressed), st32(kKept + 20, released);
    uint32_t edges[3] = {};
    for (uint32_t i = 0; i < (ld32(kParts) - 1) * 3; i++) edges[i % 3] |= ld32(kEdges + i * 4);
    st32(remotes + kHeld, held | edges[2]), st32(remotes + kPressed, pressed | edges[0]), st32(remotes + kReleased, released | edges[1]);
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
    // Since the last time it ran; before the player's part of a step the length is still that of the one before.
    const uint32_t since = ld32(kSince), g = globals(), skipped = ld32(kMoved) ? 0 : 1;
    float scale = ldf32(g_at.scale);
    uint64_t ticks = ld_ticks(g + kDelta);
    stf32(kKept, scale), st_ticks(kKept + 4, ticks);
    for (uint32_t i = 0; i < since; i++) scale += ldf32(kScales + (i + skipped) * 4), ticks += ld_ticks(kDeltas + i * 8);
    if (since) stf32(g_at.scale, scale), st_ticks(g + kDelta, ticks);
    st32(g + kPerSecond, 60);
    add_buttons();
}
void leave() {
    if (!ld32(kInside)) return;
    st32(kInside, 0);
    stf32(g_at.scale, ldf32(kKept));
    const uint32_t g = globals();
    st_ticks(g + kDelta, ld_ticks(kKept + 4));
    st32(g + kPerSecond, 60 * ld32(kParts));
    take_buttons_back();
}

// ---- What moves only once in a sixtieth is drawn moving in each of its steps all the same: in the step it moves a part of
// the way, in the next ones the rest. That is what whole units draw, and what moved once in each of the last two sixtieths.
// Only the picture: the game's own numbers stay, so this isn't in a save state.

using Matrix = std::array<float, 12>;  // 3 rows of 4
using Spot = std::array<float, 3>;
template <size_t kN> struct Seen {  // in the last step
    std::array<float, kN> at{};
    std::array<float, kN> back{};         // how far back each number is drawn
    std::array<float, kN> way{};          // how far each went when it last moved, if it is drawn in between
    std::array<uint8_t, kN> moved{};      // when each did: in that step (1), the one before (2), ..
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
// Which of its numbers are to be drawn between where they were and are. Whether there are any
template <size_t kN> bool look(Seen<kN>& now, const Seen<kN>& before, bool whole_unit) {
    if (!is_same(before.at, now.at)) return now.moved.fill(1), false;
    const uint32_t parts = ld32(kParts), sixtieth = (1u << parts) - 1;
    bool any = false;
    for (size_t i = 0; i < kN; i++) {
        const float way = now.at[i] - before.at[i];
        const uint32_t moved = now.moved[i] = (uint8_t)(before.moved[i] << 1 | (std::fabs(way) > kLeast));
        if (moved & 1) now.way[i] = (moved & sixtieth) == 1 && (whole_unit || (moved >> parts & sixtieth) == 1) ? way : 0;
        else now.way[i] = before.way[i];
        const uint32_t step = moved & sixtieth ? (uint32_t)std::countr_zero(moved) + 1 : parts;  // since it moved, with that one
        now.back[i] = now.way[i] * (float)(parts - step) / (float)parts;
        any |= now.back[i] != 0;
    }
    return any;
}
void look_at_place(Drawing& d, uint32_t function, uint32_t argument, bool follows) {
    d.back = {};
    for (uint32_t i = 0; i < std::size(kPlaceAt); i++) {
        if (!listed(List(kPlace + i), function)) continue;
        Seen<3> now;
        for (uint32_t k = 0; k < 3; k++) now.at[k] = ldf32(argument + kPlaceAt[i] + k * 4);
        if (follows && look(now, d.place, false)) d.back = now.back;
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
    const bool between = i < d.before.size() && look(now, d.before[i], !later() && d.asked == ld32(kPeriod));
    if (d.back != Spot{}) {
        const Matrix& v = g_camera.view;
        for (int r = 0; r < 12; r += 4) m[r + 3] -= v[r] * d.back[0] + v[r + 1] * d.back[1] + v[r + 2] * d.back[2];
        draw_with(c, m);
    } else if (between) {
        for (int k = 0; k < 12; k++) m[k] = now.at[k] - now.back[k];
        draw_with(c, product(g_camera.view, m));
    }
}

// In the later steps its drawing is asked for again.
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
    if (!unit || later() || n >= kMostRequests) return;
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

void push(uint32_t list, uint32_t entries, uint32_t size) {  // makes room for a new first one
    for (uint32_t at = list + entries * size - 4; at >= list + size; at -= 4) st32(at, ld32(at - size));
}
void begin_step(Cpu*) {
    leave(), take_buttons_back();
    g_drawing = nullptr, g_step++;
    const uint32_t g = globals(), parts = std::max(ld32(kParts), 1u), period = console::machine.video.fields / parts;
    const uint32_t before = ld32(kLater);
    st32(kLater, fast() && period == ld32(kPeriod) ? before + 1 : 0);
    st32(kSince, later() ? 0 : before), st32(kMoved, 0);
    st32(kPeriod, period);
    if (const uint32_t wanted = g_wanted.load(std::memory_order_relaxed); wanted != parts && !later()) {
        constexpr uint32_t kField = (uint32_t)(console::kTicksPerSecond * 1001 / 60'000) + 1;
        for (uint32_t at = kScales; at < kKept; at += 4) st32(at, 0);
        for (uint32_t i = 0; i < kMostParts; i++) stf32(kScales + i * 4, 1);
        st32(kParts, wanted > 1 ? wanted : 0), st32(kSince, 0), st32(kPeriod, console::machine.video.fields / wanted);
        st32(g + kPerSecond, 60 * wanted);
        console::machine.video.field_ticks = kField / wanted;
        g_drawings.clear();
    }
    if (!fast()) return;
    if (!later()) {
        st32(kRequests, 0);
        std::erase_if(g_drawings, [](const auto& d) { return g_step - d.second.step > kMostParts; });
    }
    push(kScales, kMostParts, 4);
    stf32(kScales, ldf32(g_at.scale));
    const uint32_t remotes = ld32(g_at.remotes);
    push(kEdges, kMostParts - 1, 12);
    st32(kEdges, ld32(remotes + kPressed)), st32(kEdges + 4, ld32(remotes + kReleased)), st32(kEdges + 8, ld32(remotes + kHeld) & kRepeated);
}
void end_step() {
    leave();
    if (!fast()) return;
    push(kDeltas, kMostParts - 1, 8);
    st_ticks(kDeltas, ld_ticks(globals() + kDelta));
}
// The last part. The sound player counts by step, so it runs once in a sixtieth, and all its fades and delays are in sixtieths.
void sounds(Cpu* c) {
    end_step();
    if (later()) c->pc = 0;
}

// A part of the step, at its call: it runs in each one
void part(Cpu*) { leave(), take_buttons_back(); }
// It runs whole, once in a sixtieth.
void part60(Cpu* c) {
    part(c);
    if (!fast()) return;
    if (later()) repeat(c, c->pc), c->pc = 0;
    else enter(c->pc);
}
void player(Cpu* c) {
    part(c);
    st32(kMoved, 1);
}
// The scripts: what they wait for may be a button of any step of a sixtieth, as most look for it 60 times a second.
void scripts(Cpu* c) {
    part(c);
    if (fast()) add_buttons();
}

// Calls through a pointer (CTR). r3 is the unit.
template <List kList, bool kWhole> void gate(Cpu* c) {
    if (!fast() || listed(kList, c->ctr) != kWhole) return;
    if (later()) repeat(c, c->r[3]), c->r[3] = 0, c->pc = 0;
    else enter(c->r[3]);
}
void npc_steps(uint32_t times, bool longer) {
    const uint32_t npcs = ld32(g_at.npcs);
    if (!npcs) return;
    const uint32_t first = ld32(npcs + 8), n = ld32(npcs + 4);
    for (uint32_t npc = first; npc < first + n * kNpcSize; npc += kNpcSize) {
        stf32(npc + kNpcSeconds, longer ? ldf32(npc + kNpcSeconds) * (float)times : ldf32(npc + kNpcSeconds) / (float)times);
        st_ticks(npc + kNpcTicks, longer ? ld_ticks(npc + kNpcTicks) * times : ld_ticks(npc + kNpcTicks) / times);
    }
}
// A script's function that keeps its own count: it begins in any step and is called again in the first ones of the sixtieths. In its script it
// may move a character by that one's length of a step.
void gate_script(Cpu* c, bool begins) {
    if (!fast() || !listed(kScript60, c->ctr)) return;
    if (later() && !begins) return repeat(c, c->r[3]), c->r[3] = 0, c->pc = 0, void();
    enter(c->r[3]);
    if (const uint32_t n = steps_since(); n > 1) st32(kNpcs, n), npc_steps(n, true);
}
void script_begins(Cpu* c) { gate_script(c, true); }
void script_again(Cpu* c) { gate_script(c, false); }
void gate_end(Cpu* c) {
    if (!ld32(kInside)) return;
    if (const uint32_t n = ld32(kNpcs)) st32(kNpcs, 0), npc_steps(n, false);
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

void skip(Cpu* c) {  // left out in the later steps, up to the place's other address
    if (later()) c->pc = 0;
}
template <int kF> void divide(Cpu* c) {  // what is added in each step
    if (fast()) c->f[kF].ps0 = (float)(c->f[kF].ps0 / ld32(kParts));
}
double part_of_share(double share) { return 1 - std::pow(std::max(0.0, 1 - share), 1.0 / ld32(kParts)); }
template <int kF> void share(Cpu* c) {  // of a distance that is covered in each step
    if (fast()) c->f[kF].ps0 = (float)part_of_share(c->f[kF].ps0);
}
template <int kF> void root(Cpu* c) {  // what a value is multiplied by in each step
    if (fast()) c->f[kF].ps0 = (float)std::pow(c->f[kF].ps0, 1.0 / ld32(kParts));
}
template <int kF> void multiply(Cpu* c) {
    if (fast()) c->f[kF].ps0 = (float)(c->f[kF].ps0 * ld32(kParts));
}
template <int kR> void multiply_steps(Cpu* c) {  // a number of steps
    if (fast()) c->r[kR] *= ld32(kParts);
}
template <int kF> void divide_twice(Cpu* c) {  // what a speed per step grows by in each step
    if (fast()) c->f[kF].ps0 = (float)(c->f[kF].ps0 / (ld32(kParts) * ld32(kParts)));
}
template <int kSum, int kF> void part_added(Cpu* c) {  // kSum + kF comes next
    if (fast()) c->f[kSum].ps0 = c->f[kSum].ps0 - c->f[kF].ps0 * (1 - 1.0 / ld32(kParts));
}
template <int kSum, int kF> void part_subtracted(Cpu* c) {  // kSum - kF comes next
    if (fast()) c->f[kSum].ps0 = c->f[kSum].ps0 + c->f[kF].ps0 * (1 - 1.0 / ld32(kParts));
}
// An animation of the map counts its time in whole milliseconds and drops the rest each time: only once a sixtieth.
void whole_milliseconds(Cpu* c) {
    const double ms = c->f[2].ps0 * (1000.0 / 60);
    if (later()) c->f[1].ps0 = (float)(c->f[1].ps0 + (ms - std::floor(ms)) * (60.0 / 1000));
}
void line_part(Cpu* c) {  // in place of the game's 0.5
    if (fast()) c->f[29].ps0 = 0.5 / ld32(kParts), c->pc = 0;
}
template <int kF, int kShare> void share_of(Cpu* c) {  // the distance itself, as its share is kept for others
    if (const double part = c->f[kShare].ps0; fast()) c->f[kF].ps0 = (float)(c->f[kF].ps0 * part_of_share(part) / part);
}
template <int kTo, int kFrom> void held(Cpu* c) {  // a count that isn't changed in the later steps
    if (later()) c->r[kTo] = c->r[kFrom], c->pc = 0;
}
// How many steps a button has been down, -1: it is up. For a comparison with one number only the steps on a full sixtieth count.
template <int kR, bool kExact> void in_sixtieths(Cpu* c) {
    int32_t& n = (int32_t&)c->r[kR];
    if (fast() && n > 0) n = kExact && n % (int32_t)ld32(kParts) ? -1 : n / (int32_t)ld32(kParts);
}
template <int kF> void round_by_part(Cpu* c) {  // cut to a whole number next: all steps of a sixtieth together are what one was
    const double f = c->f[kF].ps0 + 1e-4;
    if (fast()) c->f[kF].ps0 = std::floor(f * (ld32(kLater) + 1)) - std::floor(f * ld32(kLater));
}
template <int kF> void longer_if_more(Cpu* c) {  // the time since the last first step
    if (fast() && !later()) c->f[kF].ps0 = (float)(c->f[kF].ps0 * steps_since());
}
void keep_part_place(Cpu* c) {  // where a character's part was after the first step of the last sixtieth
    if (later() ? ld32(kLater) > 1 : ld32(kSince) > 0) c->pc = 0;
}
// The way a character (r26) went in this step, to choose its picture and side by. Those that are moved in whole steps
// would stand in the others, so the first step of a sixtieth looks at the way since the last one.
void npc_moved(Cpu* c) {
    if (!fast()) return;
    const uint32_t kept = kNpcWay + (c->r[26] - ld32(ld32(g_at.npcs) + 8)) / kNpcSize * 16, way = c->r[1] + 0x50, period = ld32(kPeriod);
    if (later()) {
        const bool first = ld32(kept) != period;
        st32(kept, period);
        for (uint32_t i = 0; i < 12; i += 4) stf32(kept + 4 + i, ldf32(way + i) + (first ? 0 : ldf32(kept + 4 + i)));
        c->pc = 0;
    } else if (ld32(kept) == period - 1)
        for (uint32_t i = 0; i < 12; i += 4) stf32(way + i, ldf32(way + i) + ldf32(kept + 4 + i));
}
template <int kR> void divide_steps(Cpu* c) {  // a number of steps for the scripts, whose steps are sixtieths
    if (fast() && !ld32(kInside)) c->r[kR] /= ld32(kParts);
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

template <int kSlot, int kA, int kB> void keep_choice(Cpu* c) {  // whether A > B, for all steps of a sixtieth
    if (!fast()) return;
    const uint32_t kept = kChoices + kSlot * 8, period = ld32(kPeriod);
    const double a = c->f[kA].ps0;
    double& b = c->f[kB].ps0;
    if (later() && ld32(kept) == period) b = ld32(kept + 4) ? a - 1 : a + 1;
    else st32(kept, period), st32(kept + 4, a > b);
}
// The frame counter stays one of sixtieths: its readers take their time from its bits.
void count_retrace(Cpu* c) {
    if (fast() && console::machine.video.fields % ld32(kParts)) c->pc = 0;
}
void shaken(Cpu* c) {  // the answer of the step before, whose samples it was
    if (later()) c->r[3] = ld8(ld32(g_at.remotes) + 0x9DC0), c->pc = 0;
}

struct Place {
    PpcFunc run;   // nullptr: an address for a list or a variable
    int32_t to;    // how far it may go on, 0: it doesn't; the number of the list or variable
    uint32_t at[7];
};
enum Variable : int32_t { kGlobals = 100, kScale, kRemotes, kScissor, kNpcWork, kCameraNumber, kDrawRequest, kCamera };
#include "rate_places.inc"

}  // namespace

void want(int steps) { g_wanted.store((uint32_t)std::clamp(steps / 60, 1, (int)kMostParts), std::memory_order_relaxed); }
int parts() { return (int)std::max(ld32(kParts), 1u); }

bool find_sites(const recomp::Program& program, std::vector<recomp::Site>& sites, std::string& err) {
    const auto known = std::ranges::find_if(kPrograms, [&](const auto& p) { return p.hash == program.sha256; });
    if (known == std::end(kPrograms)) return err = "the places for more than 60 steps a second are not known in this program", false;
    const int disc = known->column;
    for (auto& list : g_lists) list.clear();
    uint32_t* const variables[] = {&g_at.globals, &g_at.scale, &g_at.remotes, &g_at.scissor, &g_at.npcs, &g_at.camera, &g_call.draw_request, &g_call.camera};
    for (const Place& p : kPlaces) {
        const uint32_t at = p.at[disc];
        if (!at) continue;
        if (p.run) sites.push_back({at, p.run, p.to ? at + p.to : 0, p.run == begin_step ? 0 : kParts});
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
