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
#include "clock.h"
#include "interrupts.h"
#include "machine.h"
#include "scenes.h"
#include "threads.h"

namespace rate {
namespace {

std::atomic<uint32_t> g_wanted{1};  // pictures in a sixtieth
std::atomic<bool> g_possible{true};
constexpr uint32_t kSixtieth = (uint32_t)(console::kTicksPerSecond * 1001 / 60'000);  // from one retrace of the console to the next

// What has to be there again after a save state lies in the game's memory, in our part of it.
constexpr uint32_t kState = guestmap::kModBase + 0x100;
enum : uint32_t {
    kParts = kState,             // pictures in a sixtieth; 0: one, as the game was made
    kFirst = kState + 0x04,      // the retrace at which the sixtieths began to be parted; the others are counted from there
    kCounted = kState + 0x08,    // the last sixtieth whose retrace the game saw
    kSeen = kState + 0x0C,       // whether it sees this one
    kPart = kState + 0x10,       // which picture of the game's step comes next; 0: the first
    kRequests = kState + 0x14,   // how many things the step asked to be drawn
    kDue = kState + 0x18,        // the retrace at which the console would draw the step
    kWait = kState + 0x1C,       // how long that is after the one at which it is drawn first
    kSeeds = kState + 0x20,      // where the random numbers stood when it was first drawn (2)
    kStart = kState + 0x28,      // when that was
    kTook = kState + 0x30,       // the work of drawing it first
    kStep = kState + 0x38,       // the number of the step that is drawn
    kAhead = kState + 0x3C,      // the game's clocks are one retrace ahead; which of them stand still, and 1
    kBetween = kState + 0x40,    // a matrix
    kAheadBy = kState + 0x70,    // how far
    kSeedsAfter = kState + 0x78, // where the random numbers stood after it was first drawn (2)
};
struct Variables { uint32_t globals, requests, request, order, camera, seeds[2], hud; } g_at;  // how many requests, the first one, their pointers in the order they are drawn
struct Functions { uint32_t camera, picture_done, hud; } g_call;

bool fast() { return ld32(kParts) != 0; }
uint32_t g_picture_at = 0;                         // the retrace at which the last picture began
uint64_t g_picture_start = 0, g_picture_away = 0;  // the work when it did, and what others had taken by then
uint64_t g_due_away = 0;                           // the same at the retrace kDue
float g_left = 0;                                 // left()
uint32_t retraces() { return console::machine.video.fields - ld32(kFirst); }

// The addresses that rate_places.inc lists for a use
constexpr uint32_t kPlaceAt[] = {0x08, 0x14, 0x18, 0x2A0};  // kPlace + i: a drawing function whose argument has its place there
enum List : uint8_t { kPlace, kLists = kPlace + 4 };
std::vector<uint32_t> g_lists[kLists];
bool listed(List list, uint32_t address) { return std::ranges::binary_search(g_lists[list], address); }

// ---- the steps. The game's own step runs whole, once in a sixtieth and as if nothing were changed: it finds the buttons, the
// elapsed time and the frame counter of the console. The pictures between only draw again what it asked for.

uint64_t ld64(uint32_t at) { return (uint64_t)ld32(at) << 32 | ld32(at + 4); }
void st64(uint32_t at, uint64_t v) { st32(at, (uint32_t)(v >> 32)), st32(at + 4, (uint32_t)v); }

void move_time(int way) {
    const uint32_t g = ld32(g_at.globals), stopped = ld32(kAhead) - 1;
    const uint64_t by = ld64(kAheadBy);
    st32(g + 0x14, ld32(g + 0x14) + way);
    constexpr struct { uint32_t at, unless; } kClocks[] = {{0xF8, 4}, {0x100, 4}, {0x118, 1}, {0x120, 2}};
    for (const auto& k : kClocks)
        if (!(stopped & k.unless)) st64(g + k.at, way > 0 ? ld64(g + k.at) + by : ld64(g + k.at) - by);
}
// What drawing sees of the time: on the console the next retrace has been when a step is drawn. A picture before that gets the frame
// counter and the game's clocks as they will be then, and they are put back after it.
void go_ahead() {
    const uint32_t g = ld32(g_at.globals), stopped = ld32(g + 0x0C) ? 15 : ld32(g + 0x10) & 3;
    st32(kAhead, stopped + 1), st64(kAheadBy, ld64(g + 0x108));
    move_time(1);
}
void pass(Cpu* c, uint64_t work) {  // time without anything; what is due meanwhile comes at its time
    while (work) {
        const uint32_t part = (uint32_t)std::min<uint64_t>(work, (uint32_t)std::max(c->budget, 0) + 1);
        c->budget -= (int32_t)part, work -= part;
        if (c->budget < 0) ppc_clock(c);
    }
}

// The console draws the last step from its next retrace on and begins this one as soon as that is done. So does this: at the same
// time to the tick, though the first picture came earlier and the last one took less, as what moves by itself did not again.
void begin_step(Cpu* c) {
    const uint32_t parts = std::max(ld32(kParts), 1u);
    if (fast() && ld32(kDue)) {
        if (ld32(kAhead)) move_time(-1), st32(kAhead, 0);
        const uint32_t next = retraces() + 1, due = ld32(kDue);
        // Interrupts and other threads are no part of what drawing takes: others come while it is drawn the last time.
        const uint64_t took = console::work_done(c) - g_picture_start - (console::away() - g_picture_away);
        if (!again()) st64(kTook, took);
        for (uint32_t i = 0; i < 2; i++) again() ? st32(g_at.seeds[i], ld32(kSeedsAfter + i * 4)) : st32(kSeedsAfter + i * 4, ld32(g_at.seeds[i]));
        if (next <= due) {
            st32(kPart, std::min(next + parts - due, parts) - 1), st32(g_at.requests, ld32(kRequests)), c->pc = 0;
            return;
        }
        const uint64_t drawn = (ld64(kStart) + ld32(kWait)) * console::kWorkPerTick;
        if (g_picture_at == due) pass(c, ld64(kTook) > took ? ld64(kTook) - took : 0);
        else {
            while (console::work_done(c) < drawn) pass(c, drawn - console::work_done(c));
            const uint64_t since = console::work_done(c) - drawn - (console::away() - g_due_away);
            pass(c, ld64(kTook) > since ? ld64(kTook) - since : 0);
        }
        st32(kPart, 0);
    }
    // of a scene that is wound on only few pictures are seen
    if (const uint32_t wanted = scenes::fast() ? 1 : (uint32_t)rate::wanted() / 60; wanted != parts) {
        st32(kParts, wanted > 1 ? wanted : 0), st32(kFirst, console::machine.video.fields), st32(kCounted, 0), st32(kPart, 0), st32(kDue, 0);
        console::machine.video.field_ticks = kSixtieth / wanted;
        console::schedule(c, console::Event::Retrace, std::max(console::machine.video.field_start + kSixtieth / wanted, console::now(c)));
    }
}
// The retraces between are none to the game: they aren't counted, and nothing is done at them. The others are as far apart as on the console.
void between(Cpu* c) {
    if (!ld32(kSeen)) c->pc = 0;
}
void count_retrace(Cpu* c) {
    const uint32_t parts = ld32(kParts), part = retraces() % parts, sixtieth = retraces() / parts;
    console::schedule(c, console::Event::Retrace, console::machine.video.field_start + (part + 1) * kSixtieth / parts - part * kSixtieth / parts);
    st32(kSeen, sixtieth != ld32(kCounted)), st32(kCounted, sixtieth);
    if (ld32(kSeen) && sixtieth == ld32(kDue) / parts) g_due_away = console::away();
    between(c);
}
// Only a finished picture waits for any of them (r0: the count now, r30: before).
void waited(Cpu* c) {
    if (ld32(c->r[1] + 0x14) == g_call.picture_done) c->r[0] = ~c->r[30];
}

// ---- What moves is drawn moving in each picture: in the first one of a step it is a part of the way from where it was drawn
// before, in the last one all of it. Only the picture: the game's own numbers stay, so this isn't in a save state.

using Matrix = std::array<float, 12>;  // 3 rows of 4
using Spot = std::array<float, 3>;
struct Part {
    Matrix given{};      // as the game made it in the first picture; some functions move something after they have drawn it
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
uint32_t g_step = 0, g_picture = 0;  // as in kStep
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
void sort(Cpu* c) {  // a picture begins
    g_picture++, g_picture_at = retraces(), g_picture_start = console::work_done(c), g_picture_away = console::away();
    if (ld32(kStep) != g_step) g_step = ld32(kStep), g_drawings.clear(), g_cameras.clear();  // a save state
    const uint32_t parts = ld32(kParts), n = g_picture_at, due = again() ? ld32(kDue) : (n + parts - 1) / parts * parts;
    g_left = n < due ? (float)(due - n) / (float)parts : 0;  // it may begin late
    if (n < due) go_ahead();
    if (again()) {  // sorted from the same order as before, or equal ones would change theirs
        for (uint32_t i = 0; i < ld32(kRequests); i++) st32(ld32(g_at.order) + i * 4, ld32(g_at.request) + i * 16);
        for (uint32_t i = 0; i < 2; i++) st32(g_at.seeds[i], ld32(kSeeds + i * 4));  // it takes the same random numbers again
        return;
    }
    for (uint32_t i = 0; i < 2; i++) st32(kSeeds + i * 4, ld32(g_at.seeds[i]));
    st32(kDue, due), st64(kStart, console::machine.video.field_start), st32(kWait, due == n ? 0 : kSixtieth - n % parts * kSixtieth / parts);
    st32(kRequests, ld32(g_at.requests));
    st32(kStep, ++g_step);
    std::erase_if(g_drawings, [](const auto& d) { return g_step - d.second.step > 1; });
}
// Drawing it also moves its numbers and decides what they do next. Drawn once more it may do so, but nothing of that stays.
std::array<uint32_t, 100> g_hud;
bool g_hud_again = false;

void drawing_begins(Cpu* c) {  // CTR is the function, r3 the camera, r4 its argument
    if ((g_hud_again = again() && c->ctr == g_call.hud))
        for (uint32_t i = 0; i < g_hud.size(); i++) g_hud[i] = ld32(ld32(g_at.hud) + i * 4);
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
void drawing_ends(Cpu*) {
    g_drawing = nullptr;
    if (g_hud_again)
        for (uint32_t i = 0; i < g_hud.size(); i++) st32(ld32(g_at.hud) + i * 4, g_hud[i]);
}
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
    a.between = a.way == Matrix{} || left() == 0 ? a.view : inverse_view(back);
    return a;
}
void matrix_loaded(Cpu* c) {  // r3
    if (!g_drawing) return;
    Drawing& d = *g_drawing;
    const Camera& a = camera();
    const size_t i = d.next++;
    if (i >= d.parts.size()) {
        Part& now = d.parts.emplace_back();
        now.given = ld_matrix(c->r[3]);
        now.at = product(a.back, now.given);
        if (i < d.before.size() && is_same(d.before[i].at, now.at))
            for (uint32_t k = 0; k < 12; k++) now.way[k] = now.at[k] - d.before[i].at[k];
        else
            for (uint32_t k = 0; k < 3; k++) now.way[k * 4 + 3] = d.way[k];
    }
    const Part& part = d.parts[i];
    Matrix m = part.given;
    if (left() != 0 && (a.way != Matrix{} || part.way != Matrix{})) {
        m = part.at;
        for (uint32_t k = 0; k < 12; k++) m[k] -= part.way[k] * left();
        m = product(a.between, m);
    } else if (!again()) return;
    for (uint32_t k = 0; k < 12; k++) stf32(kBetween + k * 4, m[k]);
    c->r[3] = kBetween;
}

// ---- drawing functions that move something: only in the first picture of a step

void skip(Cpu* c) {  // left out, up to the place's other address
    if (again()) c->pc = 0;
}
template <int kF> void none(Cpu* c) {  // of what is added
    if (again()) c->f[kF].ps0 = 0;
}
template <int kF> void once(Cpu* c) {  // of what is multiplied by
    if (again()) c->f[kF].ps0 = 1;
}
template <int kSum, int kF> void unadded(Cpu* c) {  // kSum + kF comes next
    if (again()) c->f[kSum].ps0 -= c->f[kF].ps0;
}

struct Place {
    PpcFunc run;   // nullptr: an address for a list, a variable or a function
    int32_t to;    // how far it may go on, 0: it doesn't; the number of the list, variable or function
    uint32_t code, mask, to_code, to_mask;  // the instructions here and where it goes on; not in the mask: how far away something is
    uint32_t at[7];
};
enum Variable : int32_t { kGlobals = 100, kRequestCount, kRequest, kOrder, kCameraNumber, kSeed, kSeed2, kHud, kVariables, kCamera = kVariables, kPictureDone, kHudDrawing };  // up to kHud: at an instruction that uses it
#include "rate_places.inc"

}  // namespace

void want(int pictures) { g_wanted.store((uint32_t)std::clamp(pictures / 60, 1, 4), std::memory_order_relaxed); }
int wanted() { return possible() ? (int)g_wanted.load(std::memory_order_relaxed) * 60 : 60; }
bool possible() { return g_possible.load(std::memory_order_relaxed); }
int parts() { return (int)std::max(ld32(kParts), 1u); }
bool of_the_game() { return retraces() % (uint32_t)parts() == 0; }
bool again() { return ld32(kPart) != 0; }
float left() { return fast() ? g_left : 0; }

bool find_sites(const recomp::Program& program, const console::Map& map, std::vector<recomp::Site>& sites, std::string& err) {
    const auto drawing = std::ranges::find_if(kPlaces, [](const Place& p) { return p.to == kHudDrawing; });
    const auto its = map.find("hudDisp");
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
    uint32_t* const variables[] = {&g_at.globals, &g_at.requests, &g_at.request, &g_at.order, &g_at.camera, &g_at.seeds[0], &g_at.seeds[1], &g_at.hud, &g_call.camera, &g_call.picture_done, &g_call.hud};
    for (const Place& p : kPlaces) {
        const uint32_t at = p.at[disc];
        if (!at) continue;
        if (p.run) sites.push_back({at, p.run, p.to ? at + p.to : 0, p.run == begin_step ? 0 : kParts});
        else if (p.to >= kVariables) *variables[p.to - kGlobals] = at;
        else if (p.to >= kGlobals) *variables[p.to - kGlobals] = small[(word(at) >> 16 & 31) == 13] + (uint32_t)(int16_t)word(at);
        else g_lists[p.to].push_back(at);
    }
    for (auto& list : g_lists) std::ranges::sort(list);
    std::ranges::sort(sites, {}, &recomp::Site::address);
    const auto twice = std::ranges::adjacent_find(sites, {}, &recomp::Site::address);
    if (twice != sites.end()) return err = "two changes at one place of the program", false;
    return true;
}

}  // namespace rate
