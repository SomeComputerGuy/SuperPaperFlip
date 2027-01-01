// SPDX-License-Identifier: MPL-2.0
#include "arithmetic.h"

#include <bit>
#include <cmath>
#include <cstring>

#include "../guest_map.h"
#include "../runtime.h"
#include "hits.h"
#include "natives.h"
#include "poses.h"
#include "vectors.h"

namespace console {

namespace {

PpcFunc g_own_root = nullptr, g_own_multiply = nullptr, g_own_place = nullptr, g_own_places = nullptr, g_own_projects = nullptr, g_own_reverb = nullptr, g_own_box = nullptr, g_own_sort = nullptr, g_own_compare = nullptr;
uint32_t g_reverb_address = 0, g_sort_address = 0, g_compare_address = 0;

// __ieee754_sqrt: bit by bit, always the same number of turns; correctly rounded as this processor's root is
void root(Cpu* c) {
    constexpr int kWork = 22 * 13 + 32 * 28;
    const double x = c->f[1].ps0;
    if (!may_run(c, kWork) || !(x >= 0x1p-1022 && x <= 0x1.fffffffffffffp1023)) return g_own_root(c);
    c->budget -= kWork;
    const uint32_t frame = c->r[1] - 32;
    const double y = std::sqrt(x);
    st32(frame, c->r[1]);
    st64(frame + 8, std::bit_cast<uint64_t>(x));
    st64(frame + 16, std::bit_cast<uint64_t>(y));
    c->f[1].ps0 = y;
}

// PSMTXConcat (a, b, to): two matrices of 3 lines and 4 columns, with a fourth line of 0 0 0 1
FUSED bool multiply(Cpu* c) {
    const uint32_t a = c->r[3], b = c->r[4], to = c->r[5];
    const V4 b0 = get(b), b1 = get(b + 16), b2 = get(b + 32), last = {0, 0, 0, 1};
    V4 lines[3];
    I4 good = {-1, -1, -1, -1};
    for (uint32_t i = 0; i < 3; i++) {
        const V4 by = get(a + 16 * i);
        V4 v = b0 * ALL(by, 0);
        good &= usual(v);
        v = fused(b1, ALL(by, 1), v);
        good &= usual(v);
        v = fused(b2, ALL(by, 2), v);
        good &= usual(v);
        v = LANES(v, fused(last, ALL(by, 3), v), 0, 1, 6, 7);
        good &= usual(v);
        lines[i] = v;
    }
    if (!everywhere(good)) return false;
    const uint32_t frame = c->r[1] - 64;
    st32(frame, c->r[1]);
    st64(frame + 8, std::bit_cast<uint64_t>(c->f[14].ps0));
    st64(frame + 16, std::bit_cast<uint64_t>(c->f[15].ps0));
    st64(frame + 40, std::bit_cast<uint64_t>(c->f[31].ps0));
    for (uint32_t i = 0; i < 3; i++) put(to + 16 * i, lines[i]);
    // the second halves of these registers are not what they were: the game does not save them
    c->f[14].ps1 = lines[1][1], c->f[15].ps1 = lines[1][3], c->f[31].ps1 = 1;
    return true;
}
void multiply_matrices(Cpu* c) {
    if (!may_run(c, 0) || !plain_pairs(c) || !can_fuse() || !multiply(c)) g_own_multiply(c);
}

// PSMTXMultVec (matrix, from, to)
FUSED bool place(Cpu* c) {
    const uint32_t m = c->r[3], from = c->r[4], to = c->r[5];
    if (to + 8 > m + 32 && to < m + 48) return false;  // it writes the first two before it reads the last line
    const V4 a = get(m), b = get(m + 16), d = get(m + 32);
    V4 v = {0, 0, 0, 1};
    std::memcpy(&v, ppc_ptr(from), 12);
    v = LANES(swapped(v), v, 0, 1, 2, 7);
    const V4 xy = LANES(v, v, 0, 1, 0, 1), z1 = LANES(v, v, 2, 3, 2, 3);
    const V4 p = LANES(a, b, 0, 1, 4, 5) * xy, q = LANES(d, d, 0, 1, 0, 1) * xy;
    const V4 r = fused(LANES(a, b, 2, 3, 6, 7), z1, p), s = fused(LANES(d, d, 2, 3, 2, 3), z1, q);
    const V4 sum = LANES(r, s, 0, 2, 4, 6) + LANES(r, s, 1, 3, 5, 7);
    if (!everywhere(usual(p) & usual(q) & usual(r) & usual(s) & usual(sum))) return false;
    put(to, sum, 12);
    return true;
}
void place_point(Cpu* c) {
    if (!may_run(c, 0) || !plain_pairs(c) || !can_fuse() || !place(c)) g_own_place(c);
}

// The same result as `fused`, where it needs the second look.
V4 exactly(V4 x, V4 y, V4 z) {
    for (int i = 0; i < 4; i++) z[i] = (float)ppc_madds(x[i], y[i], z[i], 0, 0);
    return z;
}

// Many points one after the other, each by `line` into three numbers. One that needs the exact way is done again with it.
template <typename Line> FUSED INLINE void all_points(uint32_t from, uint32_t to, uint32_t count, Line line) {
    for (uint32_t end = from + 12 * count; from != end; from += 12, to += 12) {
        V4 v = {};
        std::memcpy(&v, ppc_ptr(from), 12);
        v = swapped(v);
        I4 good = {-1, -1, -1, -1};
        V4 done = line(v, [&](V4 x, V4 y, V4 z) FUSED { return x = fused(x, y, z), good &= usual(x), x; });
        if (!everywhere(good)) done = line(v, exactly);
        put(to, done, 12);
    }
}
// (matrix, from, to, count) that all_points can do: the game's loops have read the next point when they write one
bool can_place(Cpu* c, uint32_t lines, uint32_t turn) {
    const uint32_t from = c->r[4], to = c->r[5], count = c->r[6];
    if (count < 2 || count > 1 << 20 || !plain_pairs(c) || !can_fuse()) return false;
    const uint32_t size = 12 * count, work = turn * (count - 2);
    if (from != to && from < to + size && to < from + size) return false;
    if (to < c->r[3] + 16 * lines && c->r[3] < to + size) return false;
    if (!may_run(c, work)) return false;
    c->budget -= (int32_t)work;
    return true;
}

// PSMTXMultVecArray: a matrix of 3 lines; adds up in another order than PSMTXMultVec
FUSED void place_points(Cpu* c) {
    if (!can_place(c, 3, 11)) return g_own_places(c);
    const V4 a = get(c->r[3]), b = get(c->r[3] + 16), d = get(c->r[3] + 32);
    // x and y of the result in the first two places, the two halves of z in the others
    const V4 first = {a[0], b[0], d[0], d[1]}, last = {a[3], b[3], -0.0f, -0.0f}, second = {a[1], b[1], d[2], d[3]}, third = {a[2], b[2], 1, 0};
    all_points(c->r[4], c->r[5], c->r[6], [&](V4 v, auto fuse) FUSED {
        const V4 z1 = {v[2], 1, 0, 0};
        const V4 p = fuse(first, LANES(v, v, 0, 0, 0, 1), last), q = fuse(second, LANES(v, z1, 1, 1, 4, 5), p);
        return fuse(LANES(third, q, 0, 1, 6, 3), LANES(z1, z1, 0, 0, 1, 2), LANES(q, z1, 0, 1, 3, 6));
    });
}

// PSMTX44MultVecArray: a matrix of 4 lines, and the result divided by its fourth number
FUSED void project_points(Cpu* c) {
    if (!can_place(c, 4, 22)) return g_own_projects(c);
    const uint32_t frame = c->r[1] - 16;
    st32(frame, c->r[1]);
    st64(frame + 8, std::bit_cast<uint64_t>(c->f[14].ps0));
    c->f[14].ps1 = 1;
    V4 column[4];
    for (uint32_t i = 0; i < 4; i++) {
        const V4 line = get(c->r[3] + 16 * i);
        for (int k = 0; k < 4; k++) column[k][i] = line[k];
    }
    constexpr V4 kNone = {-0.0f, -0.0f, -0.0f, -0.0f}, kOne = {1, 1, 1, 1};
    all_points(c->r[4], c->r[5], c->r[6], [&](V4 v, auto fuse) FUSED {
        const V4 p = fuse(column[0], ALL(v, 0), kNone), q = fuse(column[1], ALL(v, 1), kNone);
        const V4 sum = fuse(fuse(column[2], ALL(v, 2), p), kOne, fuse(column[3], kOne, q));
        const float by = (float)ppc_divs(1, sum[3]);
        return fuse(sum, (V4){by, by, by, 0}, kNone);
    });
}

// The reverberation of the sound library (HandleReverb): for each of 96 samples and three channels some echoes, three
// combs and three filters, all of them lines of samples that go round. The arithmetic of the three channels is the
// same: they are done side by side.
constexpr int kChannels = 3;
constexpr uint32_t kSamples = 96;

// a line of samples for each channel
struct Line {
    uint32_t at[kChannels];
    V4 get(uint32_t i) const {
        const V4 v = {ldf(0, i), ldf(1, i), ldf(2, i), 0};
        return v;
    }
    void put(uint32_t i, V4 v) const {
        for (int k = 0; k < kChannels; k++) st32(at[k] + 4 * i, std::bit_cast<uint32_t>((float)v[k]));
    }
    float ldf(int k, uint32_t i) const { return std::bit_cast<float>(ld32(at[k] + 4 * i)); }
};
struct Reverb {
    Line echoes, delay, comb[3], pass[2], last;
    V4 echo[3], comb_gain[3], coefficient, damping, undamped, wet, cross, low;
};
struct Sample {  // what one sample leaves
    V4 in, comb[3], pass[2], last, low, part, out;
};
template <typename Math> INLINE bool reverberate(const Reverb& r, const uint32_t echo[3], bool delayed, uint32_t delay, const uint32_t comb[3], const uint32_t pass[2], V4 last, V4 in, V4 low, Sample& s) {
    Math m;
    const V4 e0 = m.mul(r.echo[0], r.echoes.get(echo[0])), e1 = m.mul(r.echo[1], r.echoes.get(echo[1])), e2 = m.mul(r.echo[2], r.echoes.get(echo[2]));
    const V4 echoes = m.add(e2, m.add(e0, e1));
    const V4 from = delayed ? r.delay.get(delay) : in;
    V4 sum = {};
    for (int i = 0; i < 3; i++) {
        const V4 old = r.comb[i].get(comb[i]);
        s.comb[i] = m.add(from, m.mul(old, r.comb_gain[i]));
        sum = m.add(sum, old);
    }
    V4 v = sum;
    for (int i = 0; i < 2; i++) {
        const V4 old = r.pass[i].get(pass[i]);
        s.pass[i] = m.add(v, m.mul(old, r.coefficient));
        v = m.sub(old, m.mul(s.pass[i], r.coefficient));
    }
    v = s.low = m.add(m.mul(r.undamped, v), m.mul(r.damping, low));
    s.last = m.add(v, m.mul(last, r.coefficient));
    v = m.sub(last, m.mul(s.last, r.coefficient));
    s.part = m.add(m.mul(v, r.wet), echoes);
    const V4 others = m.add(LANES(s.part, s.part, 1, 0, 0, 3), LANES(s.part, s.part, 2, 2, 1, 3));
    s.out = m.add(s.part, m.mul(others, r.cross));
    s.in = in;
    return m.ok();
}
template <typename Math> INLINE bool scaled(V4 v, float by, V4& to) {
    Math m;
    to = m.mul(v, (V4){by, by, by, 0});
    return m.ok();
}
void to_integers(V4 v, float by, const uint32_t to[kChannels], uint32_t i) {
    V4 x;
    if (!scaled<Quick>(v, by, x)) scaled<Exact>(v, by, x);
    for (int k = 0; k < kChannels; k++) st32(to[k] + 4 * i, (uint32_t)ppc_fctiwz(x[k]));
}
void turn(uint32_t& i, uint32_t length) {
    if (++i >= length) i = 0;
}

void reverb(Cpu* c) {
    constexpr int kWork = kSamples * 2 * 130 + (kSamples - 1) * 273 + 2 * PPC_CALL_WORK;
    const uint32_t buffers = c->r[3], w = c->r[4];
    const auto number = [](uint32_t at) { return std::bit_cast<float>(ld32(at)); };
    const auto all = [](float v) { return V4{v, v, v, 0}; };
    // Its constants stand together, on each disc at another place: lfs f0, 1.0f(r2) in the function says where.
    const uint32_t load = ld32(g_reverb_address + 128), constants = c->r[2] + uint32_t(int16_t(load));
    if (!may_run(c, kWork) || ld32(w + 268) || load >> 16 != 0xC002 || ld64(constants + 16) != 0x4330000080000000 || number(constants - 4) != 0) return g_own_reverb(c);
    Reverb r;
    const auto line = [&](uint32_t at, uint32_t step) { return Line{{ld32(at), ld32(at + step), ld32(at + 2 * step)}}; };
    r.echoes = line(w, 4), r.delay = line(w + 44, 4), r.last = line(w + 200, 4);
    for (uint32_t i = 0; i < 3; i++) r.comb[i] = line(w + 68 + 4 * i, 12), r.echo[i] = all(number(w + 32 + 4 * i)), r.comb_gain[i] = all(number(w + 140 + 4 * i));
    for (uint32_t i = 0; i < 2; i++) r.pass[i] = line(w + 152 + 4 * i, 8);
    uint32_t echo[3], comb[3], pass[2], last[3], comb_length[3], pass_length[2], last_length[3], delay = ld32(w + 56);
    const uint32_t echo_length = ld32(w + 24), delay_length = ld32(w + 60);
    for (uint32_t i = 0; i < 3; i++) echo[i] = ld32(w + 12 + 4 * i), comb[i] = ld32(w + 104 + 4 * i), comb_length[i] = ld32(w + 116 + 4 * i), last[i] = ld32(w + 212 + 4 * i), last_length[i] = ld32(w + 224 + 4 * i);
    for (uint32_t i = 0; i < 2; i++) pass[i] = ld32(w + 176 + 4 * i), pass_length[i] = ld32(w + 184 + 4 * i);
    const uint32_t extra_in = ld32(w + 312), extra_out = ld32(w + 316);
    uint32_t to[kChannels], more_in[kChannels] = {}, more_out[kChannels] = {};
    for (uint32_t k = 0; k < kChannels; k++) {
        to[k] = ld32(buffers + 4 * k);
        if (extra_in) more_in[k] = ld32(extra_in + 4 * k);
        if (extra_out) more_out[k] = ld32(extra_out + 4 * k);
    }
    // side by side only if no channel writes into another's lines
    struct Range { uint32_t at, size; int channel; } ranges[kChannels * 11];
    size_t n = 0;
    for (int k = 0; k < kChannels; k++) {
        const auto uses = [&](uint32_t at, uint32_t samples) { if (samples) ranges[n++] = {at, 4 * samples, k}; };
        uses(r.echoes.at[k], echo_length), uses(r.delay.at[k], delay_length), uses(r.last.at[k], last_length[k]);
        for (int i = 0; i < 3; i++) uses(r.comb[i].at[k], comb_length[i]);
        for (int i = 0; i < 2; i++) uses(r.pass[i].at[k], pass_length[i]);
        uses(to[k], kSamples);
        if (extra_in) uses(more_in[k], kSamples);
        if (extra_out) uses(more_out[k], kSamples);
    }
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < i; j++)
            if (ranges[i].channel != ranges[j].channel && ranges[i].at < ranges[j].at + ranges[j].size && ranges[j].at < ranges[i].at + ranges[i].size) return g_own_reverb(c);
    c->budget -= kWork;

    const float damping = number(w + 264), scale = number(w + 320), more_scale = number(w + 324);
    r.coefficient = all(number(w + 248)), r.damping = all(damping), r.undamped = all((float)ppc_subs(number(constants), damping));
    r.wet = all((float)ppc_muls(number(constants + 4), number(w + 308))), r.cross = all((float)ppc_muls(number(constants + 8), number(w + 300)));
    V4 low = {number(w + 252), number(w + 256), number(w + 260), 0};
    Sample s;
    for (uint32_t i = 0; i < kSamples; i++) {
        V4 in = {};
        for (uint32_t k = 0; k < kChannels; k++) in[k] = (float)(int32_t)(ld32(to[k] + 4 * i) + (extra_in ? ld32(more_in[k] + 4 * i) : 0));
        const V4 old = {r.last.ldf(0, last[0]), r.last.ldf(1, last[1]), r.last.ldf(2, last[2]), 0};
        if (!reverberate<Quick>(r, echo, delay_length != 0, delay, comb, pass, old, in, low, s)) reverberate<Exact>(r, echo, delay_length != 0, delay, comb, pass, old, in, low, s);
        low = s.low;
        if (delay_length) r.delay.put(delay, in), turn(delay, delay_length);
        for (int k = 0; k < 3; k++) r.comb[k].put(comb[k], s.comb[k]), turn(comb[k], comb_length[k]);
        for (int k = 0; k < 2; k++) r.pass[k].put(pass[k], s.pass[k]), turn(pass[k], pass_length[k]);
        for (int k = 0; k < kChannels; k++) st32(r.last.at[k] + 4 * last[k], std::bit_cast<uint32_t>((float)s.last[k])), turn(last[k], last_length[k]);
        for (uint32_t& e : echo) turn(e, echo_length);
        to_integers(s.out, scale, to, i);
        if (extra_out) to_integers(s.out, more_scale, more_out, i);
    }
    for (uint32_t i = 0; i < 3; i++) st32(w + 12 + 4 * i, echo[i]), st32(w + 104 + 4 * i, comb[i]), st32(w + 212 + 4 * i, last[i]), st32(w + 252 + 4 * i, std::bit_cast<uint32_t>((float)low[(int)i]));
    for (uint32_t i = 0; i < 2; i++) st32(w + 176 + 4 * i, pass[i]);
    if (delay_length) st32(w + 56, delay);

    // what is left on the stack
    const uint32_t before = c->r[1], frame = before - 112;
    st32(frame, before), st32(before + 4, c->lr);
    for (uint32_t i = 25; i < 32; i++) st32(before - 4 * (32 - i), c->r[i]);
    V4 whole;
    if (!scaled<Quick>(s.out, extra_out ? more_scale : scale, whole)) scaled<Exact>(s.out, extra_out ? more_scale : scale, whole);
    for (uint32_t k = 0; k < kChannels; k++) {
        if (extra_in) st32(frame + 8 + 4 * k, more_in[k] + 4 * kSamples);
        st32(frame + 20 + 4 * k, std::bit_cast<uint32_t>((float)s.part[(int)k]));
        st32(frame + 32 + 4 * k, std::bit_cast<uint32_t>((float)s.out[(int)k]));
        st32(frame + 44 + 4 * k, to[k] + 4 * kSamples);
        constexpr uint32_t kOne[] = {64, 56, 72}, kMore[] = {72, 64, 56};
        st64(frame + (extra_out ? kMore : kOne)[k], ppc_fctiwz(whole[(int)k]));
    }
}

// hitGetMapEntryBbox (room, low, high): the box around the shapes of a room that one can run into, from two corners of each
// in its own place; 0 0 0 is always in it. The game calls PSMTXMultVec twice for each shape.
FUSED bool box(Cpu* c) {
    constexpr uint32_t kActive = 1688, kGroup = 844, kRoom = 420, kCount = 392, kShapes = 396;  // the groups of rooms, a room
    constexpr uint32_t kShape = 276, kPart = 8, kMatrix = 12;                                   // a shape
    constexpr uint32_t kCorners = 60, kVertices = 92;                                           // its part of the room's file
    const uint32_t before = c->r[1], frame = before - 80, to[] = {c->r[4], c->r[5]};
    if (to[0] - before > 1 << 16 || to[1] - before > 1 << 16 || to[0] - to[1] + 11 < 23) return false;  // two places on the stack, as all callers have them
    const uint32_t rooms = ld32(g_map_work), group = rooms + ld32(rooms + kActive) * kGroup, room = group + c->r[3] * kRoom;
    const uint32_t count = ld32(room + kCount);
    if (count > 1 << 16 || !may_run(c, 3 * PPC_CALL_WORK + int64_t(count) * (80 + 2 * PPC_CALL_WORK))) return false;
    uint32_t work = 3 * PPC_CALL_WORK + 80 * count, matrix = group, corner = c->r[3] * kRoom;
    V4 low = {}, high = {}, last = {};
    I4 good = {-1, -1, -1, -1};
    for (uint32_t i = 0, shape = ld32(room + kShapes); i < count; i++, shape += kShape) {
        const uint32_t part = corner = ld32(shape + kPart);
        if (!part || !ld32(part + kVertices)) continue;
        matrix = shape + kMatrix, corner = part + kCorners + 12, work += 2 * PPC_CALL_WORK;
        const V4 a = get(matrix), b = get(matrix + 16), d = get(matrix + 32);
        const V4 xy = LANES(a, b, 0, 4, 1, 5), zw = LANES(a, b, 2, 6, 3, 7);
        const V4 x = LANES(xy, d, 0, 1, 4, 4), y = LANES(xy, d, 2, 3, 5, 5), z = LANES(zw, d, 0, 1, 6, 6), w = LANES(zw, d, 2, 3, 7, 7);
        const V4 first = get(part + kCorners), second = get(part + kCorners + 8);
        const auto take = [&](V4 by_x, V4 by_y, V4 by_z) FUSED {
            const V4 p = x * by_x, q = y * by_y, r = fused(z, by_z, p), s = w + q;
            last = r + s;
            good &= usual(p) & usual(q) & usual(r) & usual(s) & usual(last);
            const I4 less = low > last, more = high < last;
            low = (V4)(((I4)last & less) | ((I4)low & ~less)), high = (V4)(((I4)last & more) | ((I4)high & ~more));
        };
        take(ALL(first, 0), ALL(first, 1), ALL(first, 2));
        take(ALL(second, 1), ALL(second, 2), ALL(second, 3));
    }
    if (!everywhere(good)) return false;
    c->budget -= (int32_t)work;
    st32(frame, before), st32(before + 4, c->lr);
    for (uint32_t i = 27; i < 32; i++) st32(before - 4 * (32 - i), c->r[i]);
    for (uint32_t at = 20; at < 44; at += 4) st32(frame + at, 0);
    if (matrix != group) put(frame + 8, last, 12);
    put(to[0], low, 12), put(to[1], high, 12);
    c->r[3] = matrix, c->r[4] = corner;
    return true;
}
void box_of_room(Cpu* c) {
    if (c->preempt || !plain_pairs(c) || !can_fuse() || !box(c)) g_own_box(c);
}

// What is drawn, by its depth: (a, b), the addresses of two entries of a list of pointers
int32_t compare(float a, float b) { return a > b ? 1 : a < b ? -1 : 0; }
float depth_of(uint32_t drawn) { return std::bit_cast<float>(ld32(ld32(drawn) + 4)); }
void compare_depths(Cpu* c) {
    if (c->preempt) return g_own_compare(c);
    c->r[3] = (uint32_t)compare(depth_of(c->r[3]), depth_of(c->r[4]));
}

// The inner function of the game's qsort: sorts a list of pointers, by calls of a function that compares two. With the one above its
// numbers are read only once. Things of the same depth stay in the order that the game's own leaves them in, and so do the addresses on
// the stack and its variables: hence the same steps with the same registers.
struct Sorting {
    static constexpr uint32_t kMost = 3072;  // the game stops with more
    struct Item { uint32_t pointer; float depth; } items[kMost];
    uint32_t list, address;
    int64_t work = 0, most;
    uint32_t compares, left, right, high, last, moved;  // the game's variables

    Item& at(uint32_t a) { return items[(a - list) / 4]; }
    int32_t compared(uint32_t a, uint32_t b) { return work += PPC_CALL_WORK, compare(at(a).depth, at(b).depth); }
    void swap(uint32_t a, uint32_t b) { moved = at(a).pointer, std::swap(at(a), at(b)); }
    void back(uint32_t from, uint32_t to) { work += (from - to) / 4 + 1; }

    // `r`: registers 22 to 31 as they are at the call
    bool sort(uint32_t from, uint32_t count, uint32_t stack, uint32_t lr, const uint32_t r[10]) {
        st32(stack - 48, stack), st32(stack + 4, lr);
        for (uint32_t i = 0; i < 10; i++) st32(stack - 40 + 4 * i, r[i]);
        uint32_t pivot = r[2], start = r[3], middle = r[4], step = r[6];
        for (;; back(0x598, 0x24)) {
            if (work > most) return false;
            const uint32_t end = last = from + 4 * (count - 1);
            if (count == 2) {
                if (compared(from, end) > 0) swap(from, end);
                return true;
            }
            if (count == 4) {
                left = from, middle = high = end, right = end - 4;
            } else if (count < 40) {
                middle = from + 4 * (count / 2);
                if (compared(from, end) > 0) {
                    if (compared(from, middle) < 0) moved = at(end).pointer, std::swap(at(end), at(middle)), std::swap(at(middle), at(from));
                    else if (compared(middle, end) < 0) moved = at(from).pointer, std::swap(at(from), at(middle)), std::swap(at(middle), at(end));
                    else swap(from, end);
                } else if (compared(from, middle) > 0) {
                    swap(from, middle);
                } else if (compared(middle, end) > 0) {
                    swap(middle, end);
                }
                if (count == 3) return true;
                left = from + 4, high = last, right = last - 4;
            } else {
                // about the root of their number, evenly spread, until the one in the middle is right
                uint32_t bits = ~0u, half = 32, log = 63;
                for (; bits; back(0x23C, 0x200)) {
                    const uint32_t next = half >> 1, one = bits & count;
                    bits &= bits << (next ? next : 1);
                    if (one) log -= half;
                    else bits = half > 31 ? 0 : bits >> half;
                    half = next;
                }
                const uint32_t size = log <= 32 ? 32 - log : 0, few = size & 1 ? 1u << (size >> 1) : uint32_t(int32_t(count) >> (size >> 1));
                const uint32_t apart = count / few;
                step = 4 * apart, start = from, last = from + (few - 1) * step, middle = from + uint32_t(int32_t(few + (few >> 31)) >> 1) * step;
                for (;; back(0x3FC, 0x2A4)) {
                    if (work > most) return false;
                    left = start, high = right = last;
                    const uint32_t between = (last - start) / 4;
                    pivot = start + between / 2 / apart * step;
                    for (;; back(0x394, 0x318)) {
                        int32_t order = 0;
                        for (; right >= left; right -= step) {
                            back(0x320, 0x2E0);
                            if ((order = compared(right, pivot)) < 0) break;
                            if (order > 0) high = right;
                        }
                        if (order >= 0) break;
                        for (; left < right; left += step) {
                            back(0x3AC, 0x330);
                            if ((order = compared(left, pivot)) >= 0) break;
                        }
                        if (order < 0) break;
                        swap(left, right);
                        if (order > 0) high = right;
                        else pivot = right;
                        left += step, right -= step;
                    }
                    uint32_t next = high;
                    if (high < pivot) swap(high, pivot), next = high + step;
                    if (next <= middle) start = next;
                    else if (right >= middle) last = right;
                    else break;
                    if (start >= last) break;
                }
                left = from, last = high = right = end;
            }
            for (;; back(0x4D0, 0x450)) {
                int32_t order = 0;
                for (; right >= left; right -= 4) {
                    back(0x45C, 0x418);
                    if ((order = compared(right, middle)) < 0) break;
                    if (order > 0) high = right;
                }
                if (order >= 0) break;
                for (; left < right; left += 4) {
                    back(0x4E8, 0x46C);
                    if ((order = compared(left, middle)) >= 0) break;
                }
                if (order < 0) break;
                swap(left, right);
                if (order > 0) high = right;
                else middle = right;
                left += 4, right -= 4;
            }
            uint32_t above = high;
            if (high < middle) swap(high, middle), above = high += 4;
            uint32_t other = above, other_end = last;  // the smaller part is sorted by a call
            if (int32_t(right - from) / 4 < int32_t(last - above) / 4) {
                other = from, other_end = right;
                left = right, right = from, from = above;
            } else {
                left = last, last = right, right = above;
            }
            count = uint32_t(int32_t(last - from) / 4) + 1;
            if (other_end > other) {
                work += PPC_CALL_WORK;
                const uint32_t now[10] = {from, count, pivot, start, middle, end, step, 32, 0, 1};
                if (!sort(other, uint32_t(int32_t(other_end - other) / 4) + 1, stack - 48, address + 0x594, now)) return false;
            }
            if (count <= 1) return true;
        }
    }
};
void sort_drawn(Cpu* c) {
    const uint32_t list = c->r[3], count = c->r[4], code = g_sort_address;
    Sorting s;
    bool good = !c->preempt && count >= 2 && count <= Sorting::kMost;
    const struct { uint32_t offset, code, Sorting::* to; } variables[] = {{0x3C, 0x818D, &Sorting::compares}, {0x80, 0x92CD, &Sorting::left}, {0x8C, 0x906D, &Sorting::right}, {0x88, 0x936D, &Sorting::high}, {0x34, 0x936D, &Sorting::last}, {0x64, 0x906D, &Sorting::moved}};
    uint32_t places[6];
    for (size_t i = 0; i < 6; i++) {  // the game's own says where its variables are: on each disc at another place
        const uint32_t load = ld32(code + variables[i].offset);
        good &= load >> 16 == variables[i].code;
        places[i] = c->r[13] + uint32_t(int16_t(load));
        s.*variables[i].to = ld32(places[i]);
    }
    if (!good || s.compares != g_compare_address) return g_own_sort(c);
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t drawn = ld32(list + 4 * i), object = ld32(drawn);
        if (drawn - list < 4 * count || object + 4 - list < 4 * count) return g_own_sort(c);
        s.items[i] = {drawn, std::bit_cast<float>(ld32(object + 4))};
    }
    s.list = list, s.address = code, s.most = c->budget;
    if (!s.sort(list, count, c->r[1], c->lr, c->r + 22) || s.work > s.most) return g_own_sort(c);
    c->budget -= (int32_t)s.work;
    for (uint32_t i = 0; i < count; i++) st32(list + 4 * i, s.items[i].pointer);
    for (size_t i = 1; i < 6; i++) st32(places[i], s.*variables[i].to);
}

}  // namespace

std::span<const Arithmetic> arithmetic() {
    static const Arithmetic all[] = {
        {"__ieee754_sqrt", root, &g_own_root}, {"PSMTXConcat", multiply_matrices, &g_own_multiply}, {"PSMTXMultVec", place_point, &g_own_place},
        {"PSMTXMultVecArray", place_points, &g_own_places}, {"PSMTX44MultVecArray", project_points, &g_own_projects}, {"HandleReverb", reverb, &g_own_reverb, &g_reverb_address},
        {"hitGetMapEntryBbox", box_of_room, &g_own_box}, {"compareDepths", compare_depths, &g_own_compare, &g_compare_address}, {"sortDrawn", sort_drawn, &g_own_sort, &g_sort_address},
        {"hitRays", hit_rays, &g_own_hit_rays, &g_hit_rays_address}, {"hitCheckVecFilter", hit_ray, &g_own_hit_ray, &g_hit_ray_address}, {"animPoseMain", pose, &g_own_pose, &g_pose_address}};
    return all;
}

}  // namespace console
