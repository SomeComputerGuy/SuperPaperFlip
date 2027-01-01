// SPDX-License-Identifier: MPL-2.0
#include "rate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iterator>
#include <unordered_map>

#include "../guest_map.h"
#include "../runtime.h"
#include "aside.h"
#include "clock.h"
#include "interrupts.h"
#include "machine.h"
#include "scenes.h"

namespace rate {

void (*g_before_picture)(int part, int parts) = nullptr;

namespace {

std::atomic<uint32_t> g_wanted{1};  // pictures in a sixtieth
std::atomic<bool> g_possible{true};

constexpr uint32_t kAhead = guestmap::kModBase + 0x100;    // not 0 while a picture is drawn ahead: only then do the places below do anything
constexpr uint32_t kBetween = guestmap::kModBase + 0x110;  // a matrix
struct { uint32_t globals, camera; } g_at;
struct { uint32_t camera, loop, before, draw, done; } g_call;  // loop: the three calls of the game's endless loop that make a picture

// The addresses that rate_places.inc lists for a use
constexpr uint32_t kPlaceAt[] = {0x08, 0x14, 0x18, 0x2A0};  // kPlace + i: a drawing function whose argument has its place there
enum List : uint8_t { kPlace, kLists = kPlace + 4 };
std::vector<uint32_t> g_lists[kLists];
bool listed(List list, uint32_t address) { return std::ranges::binary_search(g_lists[list], address); }

uint32_t g_parts = 1, g_part = 0;  // pictures in this sixtieth; the one that is due, the last one is the game's own
bool g_waits = false;              // the game's thread has done its step and waits for the retrace to draw it
Cpu g_there;                       // its registers there
uint32_t g_thread = 0;
float g_left = 0;                  // left()
uint32_t g_step = 0, g_drawn_step = ~0u, g_picture = 0;  // g_drawn_step: that was drawn ahead
uint32_t g_refused_until = 0;

uint64_t ld64(uint32_t at) { return (uint64_t)ld32(at) << 32 | ld32(at + 4); }
void st64(uint32_t at, uint64_t v) { st32(at, (uint32_t)(v >> 32)), st32(at + 4, (uint32_t)v); }

// ---- What moves is drawn moving in each picture: in the first one of a step it is a part of the way from where it was drawn
// before. The last one is the game's own, with all of it.

using Matrix = std::array<float, 12>;  // 3 rows of 4
using Spot = std::array<float, 3>;
struct Part {
    Matrix at{}, way{};  // in the world; since the last step
};
struct Drawing {
    uint32_t step = 0;               // the last one it was drawn in
    std::vector<Part> parts, before; // in the order they are drawn, now and in the last step
    Spot place{}, way{};             // of a character or object: for its parts that weren't there before
    uint32_t picture = 0;
    size_t next = 0;                 // of the parts, in this picture
};
struct Key {
    uint32_t camera, function, argument;
    bool operator==(const Key&) const = default;
};
struct Hash {
    size_t operator()(const Key& k) const { return (k.argument ^ k.function << 8 ^ k.camera) * 0x9E3779B97F4A7C15 >> 16; }
};
struct Camera {
    uint32_t step = 0;
    Matrix view, back, way;  // back: its place in the world
    Matrix between;          // the view of this picture
    uint32_t picture = 0;
};
std::unordered_map<Key, Drawing, Hash> g_drawings;
std::unordered_map<uint32_t, Camera> g_cameras;
Drawing* g_drawing = nullptr;  // is being drawn
constexpr uint32_t kView = 0x54;     // in a camera
constexpr float kFarthest = 40;      // the way in a sixtieth: more is another place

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
void look_at_place(Drawing& d, uint32_t function, uint32_t argument, bool follows) {
    for (uint32_t i = 0; i < std::size(kPlaceAt); i++) {
        if (!listed(List(kPlace + i), function)) continue;
        Spot now;
        for (uint32_t k = 0; k < 3; k++) now[k] = ldf32(argument + kPlaceAt[i] + k * 4);
        d.way = {};
        if (follows && is_same(d.place, now))
            for (uint32_t k = 0; k < 3; k++) d.way[k] = now[k] - d.place[k];
        d.place = now;
        return;
    }
}
void drawing_begins(Cpu* c) {  // CTR is the function, r3 the camera, r4 its argument
    Drawing& d = g_drawings[{c->r[3], c->ctr, c->r[4]}];
    g_drawing = &d;
    if (d.step != g_step) {
        const bool follows = d.step + 1 == g_step;
        look_at_place(d, c->ctr, c->r[4], follows);
        std::swap(d.before, d.parts);
        if (!follows) d.before.clear();
        d.parts.clear();
        d.step = g_step;
    }
    if (d.picture != g_picture) d.picture = g_picture, d.next = 0;
}
void drawing_ends(Cpu*) { g_drawing = nullptr; }
const Camera& camera() {  // whose view the matrices are made for; its pointer is read as in the game's function
    Camera& a = g_cameras[ld32(g_at.camera)];
    if (a.picture == g_picture) return a;
    const uint32_t pointers = ld32(g_call.camera + 4) << 16, its = ld32(pointers + (int16_t)ld32(g_call.camera + 8) + ld32(g_at.camera) * 4);
    a.picture = g_picture;
    if (a.step != g_step) {
        a.view = ld_matrix(its + kView);
        Matrix back = inverse_view(a.view);
        constexpr Matrix kNone = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        const Matrix both = product(back, a.view);
        for (uint32_t i = 0; i < 12; i++)
            if (i % 4 < 3 && std::fabs(both[i] - kNone[i]) > 1e-3f) {  // it does more than that: what is before the eye counts as the world
                a.view = back = kNone;
                break;
            }
        const bool same = a.step + 1 == g_step && is_same(a.back, back);
        for (uint32_t i = 0; i < 12; i++) a.way[i] = same ? back[i] - a.back[i] : 0;
        a.back = back, a.step = g_step;
    }
    Matrix back = a.back;
    for (uint32_t i = 0; i < 12; i++) back[i] -= a.way[i] * left();
    a.between = a.way == Matrix{} ? a.view : inverse_view(back);
    return a;
}
void matrix_loaded(Cpu* c) {  // r3
    if (!g_drawing) return;
    Drawing& d = *g_drawing;
    const Camera& a = camera();
    const size_t i = d.next++;
    if (i >= d.parts.size()) {
        Part& now = d.parts.emplace_back();
        now.at = product(a.back, ld_matrix(c->r[3]));
        if (i < d.before.size() && is_same(d.before[i].at, now.at))
            for (uint32_t k = 0; k < 12; k++) now.way[k] = now.at[k] - d.before[i].at[k];
        else
            for (uint32_t k = 0; k < 3; k++) now.way[k * 4 + 3] = d.way[k];
    }
    const Part& part = d.parts[i];
    if (a.way == Matrix{} && part.way == Matrix{}) return;
    Matrix m = part.at;
    for (uint32_t k = 0; k < 12; k++) m[k] -= part.way[k] * left();
    m = product(a.between, m);
    for (uint32_t k = 0; k < 12; k++) stf32(kBetween + k * 4, m[k]);
    c->r[3] = kBetween;
}

// ---- when. The game's endless loop draws a step, makes the next one while the graphics chip works, and waits for the retrace; then
// it draws that one. In this wait the pictures between are drawn, by the functions of the same loop, and nothing of them stays (aside.h).
// The game does all it does as if they had not been, its own picture too.

constexpr uint32_t kRefusedFor = 10, kLongestRefused = 320;  // steps, and twice as many each time that it fails again

// What drawing sees of the time: on the console the retrace has been, and the game has counted it.
void count_retrace() {
    const uint32_t g = ld32(g_at.globals), stopped = ld32(g + 0x0C) ? 15 : ld32(g + 0x10) & 3;
    const uint64_t by = ld64(g + 0x108);
    st32(g + 0x14, ld32(g + 0x14) + 1);
    constexpr struct { uint32_t at, unless; } kClocks[] = {{0xF8, 4}, {0x100, 4}, {0x118, 1}, {0x120, 2}};
    for (const auto& k : kClocks)
        if (!(stopped & k.unless)) st64(g + k.at, ld64(g + k.at) + by);
}

uint32_t g_refused_for = kRefusedFor;

void draw_ahead(Cpu* c) {
    st32(kAhead, 1);
    count_retrace();
    for (const uint32_t function : {g_call.before, g_call.draw, g_call.done}) console::call_game(c, function);
}

void picture(Cpu* c) {
    if (g_step < g_refused_until) return;
    if (g_before_picture) g_before_picture((int)g_part, (int)g_parts);
    g_left = (float)(g_parts - g_part) / (float)g_parts;
    g_picture++;
    if (g_drawn_step != g_step) std::erase_if(g_drawings, [](const auto& d) { return g_step - d.second.step > 1; });
    if (!console::aside::run(c, g_there, g_thread, draw_ahead)) {
        LOG("[rate] a picture between two steps cannot be drawn: %s", console::aside::why());
        g_refused_until = g_step + g_refused_for;
        g_refused_for = std::min(2 * g_refused_for, kLongestRefused);
    } else {
        g_refused_for = kRefusedFor;
    }
    g_drawing = nullptr, g_left = 0, g_drawn_step = g_step;
}

// A part of a sixtieth is over.
bool part_ends(Cpu* c) {
    if (console::interrupted() || !(c->msr & PPC_MSR_EE)) return false;
    const auto& v = console::machine.video;
    if (g_waits) picture(c);
    if (++g_part < g_parts) console::set_own_event(c, {v.field_start + (uint64_t)v.field_ticks * g_part / g_parts, part_ends});
    return true;
}

void waits(Cpu* c) {  // the last function of the loop is about to wait for the retrace
    if (console::aside::running()) {
        c->pc = 0;  // that picture is done
        return;
    }
    if (ld32(ld32(c->r[1]) + 4) != g_call.loop + 16) return;
    g_step++;
    if (g_parts == 1) return;
    g_there = *c, g_thread = ld32(console::kCurrentThread), g_waits = true;
    // the step took longer than until the first picture: it is drawn now
    const auto& v = console::machine.video;
    if (const uint32_t now = (uint32_t)((console::now(c) - v.field_start) * g_parts / v.field_ticks); g_part > 1 && now == g_part - 1) {
        g_part--;
        picture(c);
        g_part++;
    }
}

struct Place {
    PpcFunc run;   // nullptr: an address for a list, a variable or a function
    int32_t to;    // how far it may go on, 0: it doesn't; the number of the list, variable or function
    uint32_t code, mask, to_code, to_mask;  // the instructions here and where it goes on; not in the mask: how far away something is
    uint32_t at[7];
};
enum Variable : int32_t { kGlobals = 100, kCameraNumber, kVariables, kCamera = kVariables, kLoop, kDisc };  // up to kVariables: at an instruction that uses it
#include "rate_places.inc"

}  // namespace

void want(int pictures) { g_wanted.store((uint32_t)std::clamp(pictures / 60, 1, 4), std::memory_order_relaxed); }
int wanted() { return possible() ? (int)g_wanted.load(std::memory_order_relaxed) * 60 : 60; }
bool possible() { return g_possible.load(std::memory_order_relaxed); }
bool again() { return g_drawn_step == g_step; }
float left() { return g_left; }

void retrace(Cpu* c) {
    g_waits = false;
    // of a scene that is wound on only few pictures are seen
    const uint32_t before = g_parts;
    g_parts = scenes::fast() ? 1 : (uint32_t)wanted() / 60, g_part = 1;
    if (g_parts == 1 && before > 1) console::aside::no_more();
    const auto& v = console::machine.video;
    if (g_parts > 1) console::set_own_event(c, {v.field_start + v.field_ticks / g_parts, part_ends});
}
void state_loaded() {
    console::bring_back({});
    g_waits = false, g_parts = 1;
    g_drawings.clear(), g_cameras.clear();
}

bool find_sites(const recomp::Program& program, const console::Map& map, std::vector<recomp::Site>& sites, std::string& err) {
    const auto drawing = std::ranges::find_if(kPlaces, [](const Place& p) { return p.to == kDisc; });
    const auto its = map.find("dispDraw");
    const size_t disc = its == map.end() ? std::size(drawing->at) : (size_t)(std::ranges::find(drawing->at, its->second) - drawing->at);
    if (disc == std::size(drawing->at)) return err = "the places for more than 60 pictures a second are not known in this program", false;
    const auto word = [&](uint32_t at) { return program.inText(at) ? program.word(at) : 0; };
    uint32_t small[2] = {};  // r2 and r13: set in the start-up code by lis and ori
    for (uint32_t i = 0; i < 2; i++)
        for (uint32_t at = program.entry, r = i ? 13 : 2; at < program.entry + 0x1000 && !small[i]; at += 4)
            if (word(at) >> 16 == (0x3C00 | r << 5) && word(at + 4) >> 16 == (0x6000 | r << 5 | r)) small[i] = word(at) << 16 | (word(at + 4) & 0xFFFF);
    g_possible = small[0] && small[1] && std::ranges::all_of(kPlaces, [&](const Place& p) {
        const uint32_t at = p.at[disc];
        return !at || ((word(at) & p.mask) == p.code && (!p.to_mask || (word(at + p.to) & p.to_mask) == p.to_code));
    });
    if (!g_possible) return LOG("[rate] the program was changed where more than 60 pictures a second need it as it was"), true;
    for (auto& list : g_lists) list.clear();
    uint32_t disc_at;
    uint32_t* const variables[] = {&g_at.globals, &g_at.camera, &g_call.camera, &g_call.loop, &disc_at};
    for (const Place& p : kPlaces) {
        const uint32_t at = p.at[disc];
        if (!at) continue;
        if (p.run) sites.push_back({at, p.run, p.to ? at + p.to : 0, p.run == waits ? 0 : kAhead});
        else if (p.to >= kVariables) *variables[p.to - kGlobals] = at;
        else if (p.to >= kGlobals) *variables[p.to - kGlobals] = small[(word(at) >> 16 & 31) == 13] + (uint32_t)(int16_t)word(at);
        else g_lists[p.to].push_back(at);
    }
    if (!std::ranges::all_of(std::array{0u, 4u, 12u}, [&](uint32_t i) { return (word(g_call.loop + i) & 0xFC000003) == 0x48000001; })) return err = "the program's loop is not as expected", false;
    const auto called = [&](uint32_t at) { return at + ((int32_t)(word(at) << 6) >> 6 & ~3); };
    g_call.before = called(g_call.loop), g_call.draw = called(g_call.loop + 4), g_call.done = called(g_call.loop + 12);
    for (auto& list : g_lists) std::ranges::sort(list);
    std::ranges::sort(sites, {}, &recomp::Site::address);
    const auto twice = std::ranges::adjacent_find(sites, {}, &recomp::Site::address);
    if (twice != sites.end()) return err = "two changes at one place of the program", false;
    return true;
}

}  // namespace rate
