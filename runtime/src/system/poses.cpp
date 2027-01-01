// SPDX-License-Identifier: MPL-2.0
#include "poses.h"

#include <cstring>

#include "../guest_map.h"
#include "../recomp/interpreter.h"
#include "stack.h"
#include "vectors.h"

namespace console {

PpcFunc g_own_pose = nullptr;
uint32_t g_pose_address = 0;

namespace {

constexpr uint32_t kPose = 392, kKey = 44;  // the size of a pose and of a key of an animation
constexpr double kStep = 0.0625;            // changes of points are in sixteenths

float one(float v, double exact_a, double exact_c, double exact_b) {  // v, if the console gets that for a * c + b
    return usual((V4){v, 0, 0, 0})[0] ? v : (float)ppc_madds(exact_a, exact_c, exact_b, 0, 0);
}

// Copies words as the game's function does, called at `at`.
void copy_words(Cpu* c, uint32_t to, uint32_t from, uint32_t size, uint32_t at) {
    if (to - from < size || from - to < size) {
        c->r[3] = to, c->r[4] = from, c->r[5] = size;
        return call(c, called_at(at), at);
    }
    std::memcpy(ppc_ptr(to), ppc_ptr(from), size);
    c->lr = at + 4;
    c->budget -= PPC_CALL_WORK + 3 * int32_t(size / 4 - 1);
}

// Changes of points: how many points further on, then three steps. `by` is what a step is worth.
FUSED void move_points(Cpu* c, uint32_t change, uint32_t count, uint32_t point, float by, bool step_first) {
    typedef int8_t C4 __attribute__((vector_size(4)));
    if (!count) return;
    const V4 bys = {by, by, by, by};
    for (const uint32_t end = change + 4 * count; change != end; change += 4) {
        C4 bytes;
        std::memcpy(&bytes, ppc_ptr(change), 4);
        const V4 all = __builtin_convertvector(__builtin_convertvector(bytes, I4), V4), steps = LANES(all, all, 1, 2, 3, 3);
        point += 12 * uint32_t(uint8_t(bytes[0]));
        const V4 was = get(point), old = LANES(was, was, 0, 1, 2, 2);
        V4 is = fused(steps, bys, old);
        if (!everywhere(usual(is)))
            for (int i = 0; i < 3; i++) is[i] = (float)(step_first ? ppc_madds(by, steps[i], old[i], 0, 0) : ppc_madds(steps[i], by, old[i], 0, 0));
        put(point, is, 12);
    }
    c->budget -= 16 * int32_t(count - 1);
}

// The game does eight at once, then the rest one by one: `many` and `few` are the instructions of a turn.
void turns(Cpu* c, uint32_t count, int32_t many, int32_t few) {
    const uint32_t eights = count > 8 ? (count - 1) / 8 : 0, rest = count - 8 * eights;
    if (eights) c->budget -= many * int32_t(eights - 1);
    if (rest) c->budget -= few * int32_t(rest - 1);
}

// all that one key changes; `pose` has the places of the points, `animation` those of the changes
void change_by_key(Cpu* c, uint32_t key, uint32_t animation, uint32_t pose) {
    const auto list = [&](uint32_t which, uint32_t of, uint32_t size) { return ld32(animation + of) + size * ld32(key + which); };
    move_points(c, list(4, 44, 4), ld32(key + 8), ld32(pose + 80), (float)kStep, true);
    move_points(c, list(12, 48, 4), ld32(key + 16), ld32(pose + 88), (float)kStep, true);
    uint32_t n = ld32(key + 32), from = list(28, 56, 2), to = ld32(pose + 96);
    for (uint32_t i = 0; i < n; i++, from += 2) to += ld8(from), st8(to, uint8_t(ld8(to) + ld8(from + 1)));
    turns(c, n, 42, 7);
    n = ld32(key + 40), from = list(36, 60, 4), to = ld32(pose + 104);
    for (uint32_t i = 0; i < n; i++, from += 4) {
        to += 4 * ld8(from);
        const float by = (int8_t)ld8(from + 1), was = number(to);
        store(to, one(was + by * (float)kStep, kStep, by, was));
    }
    if (n) c->budget -= 8 * int32_t(n - 1);
    n = ld32(key + 24), from = list(20, 52, 12), to = ld32(pose + 112);
    for (uint32_t i = 0; i < n; i++, from += 12) {
        to += 24 * ld8(from), st8(to, uint8_t(ld8(to) + ld8(from + 1)));
        for (uint32_t k = 4; k < 12; k += 4) store(to + k, ppc_adds(number(to + k), number(from + k)));
    }
    turns(c, n, 114, 16);
}
// the most that change_by_key takes
int64_t work_of_key(uint32_t key) {
    return 352 + 16 * (int64_t(ld32(key + 8)) + ld32(key + 16) + ld32(key + 24)) + 7 * int64_t(ld32(key + 32)) + 8 * int64_t(ld32(key + 40));
}
bool sane(uint32_t key) { return ld32(key + 8) < 1 << 20 && ld32(key + 16) < 1 << 20 && ld32(key + 24) < 1 << 20 && ld32(key + 32) < 1 << 20 && ld32(key + 40) < 1 << 20; }

// Angles and sizes between two keys: a curve through both, whose slopes at the keys are the tangents of whole degrees.
FUSED void move_angles(Cpu* c, uint32_t change, uint32_t count, uint32_t value, uint32_t tangents, double t, double time) {
    if (!count) return;
    const double t2 = ppc_muls(t, t), t3 = ppc_muls(t, t2);
    const float start = (float)ppc_adds(t, ppc_madds(2, t2, t3, 1, 1)), step = (float)ppc_madds(-2, t3, ppc_muls(3, t2), 0, 0), end = (float)ppc_subs(t3, t2);
    for (const uint32_t last = change + 4 * count; change != last; change += 4) {
        value += 4 * ld8(change);
        const int8_t from = (int8_t)ld8(change + 2), to = (int8_t)ld8(change + 3);
        if (to >= 89 || to <= -89) continue;
        const double by = ppc_muls(kStep, (int8_t)ld8(change + 1)), a = ppc_muls(time, number(tangents + 4 * uint32_t(int32_t(from)))), b = ppc_muls(time, number(tangents + 4 * uint32_t(int32_t(to))));
        store(value, ppc_adds(number(value), ppc_madds(end, b, ppc_madds(step, by, ppc_muls(start, a), 0, 0), 0, 0)));
    }
    c->budget -= 36 * int32_t(count - 1);
}

// animPoseMain (number of the pose). Its registers are used as the game uses them: it can go on by itself from the places where it is called back.
bool pose_main(Cpu* c) {
    constexpr uint32_t kFrame = 96, kSaved = 64, kHead = 30000;
    constexpr uint32_t kWorkCode = 0x34, kTimeCode = 0x218, kTurnedCode = 0x1318, kKeysCode = 0x43C;
    const uint32_t code = g_pose_address, id = c->r[3], before = c->r[1], frame = before - kFrame, back = c->lr;
    const uint32_t load_work = ld32(code + kWorkCode), load_time = ld32(code + kTimeCode);
    if (!may_run(c, kHead) || load_work >> 16 != 0x808D || load_time >> 16 != 0x80CD || ld32(code + 0x1248) >> 16 != 0x3CA0 || ld32(code + 0x1258) >> 16 != 0x38A5) return false;
    const uint32_t work = ld32(c->r[13] + uint32_t(int16_t(load_work)));
    if (id >= ld32(work + 20) || (int32_t)id < 0) return false;
    const uint32_t pose = ld32(work + 16) + kPose * id;
    if (!(ld32(pose) & 1) || ld32(pose + 152) != ~0u) return false;  // it is drawn with another one, that is moved first
    const uint32_t file = ld32(ld32(ld32(ld32(work) + 16 * ld32(pose + 16) + 8) + 164)), animation = ld32(ld32(file + 428) + 64 * ld32(pose + 20) + 60);
    if (animation && (ld32(animation + 8) > 400 || ld32(animation + 32) > 400)) return false;

    st32(frame, before), st32(before + 4, back);
    keep(c, frame + 80, frame + 88, 2);
    for (uint32_t i = 18; i < 32; i++) st32(frame + kSaved - 4 * (32 - i), c->r[i]);
    c->r[1] = frame;
    c->budget -= PPC_CALL_WORK;
    const auto leave = [&] {
        give_back(c, frame + 80, frame + 88, 2);
        for (uint32_t i = 18; i < 32; i++) c->r[i] = ld32(frame + kSaved - 4 * (32 - i));
        c->budget -= PPC_CALL_WORK;
        c->r[1] = before, c->lr = back;
        return true;
    };
    c->gqr[2] = 0x00040004, c->gqr[3] = 0x00050005, c->gqr[4] = 0x00060006, c->gqr[5] = 0x00070007;
    if (!animation) return leave();
    const bool lent = ld32(work + 232);  // the places for the points of this picture
    const uint32_t points = ld32(lent ? work + 248 : pose + 84), directions = ld32(lent ? work + 252 : pose + 92), times = ld32(animation + 36), again = ld32(times);
    c->r[18] = id, c->r[20] = ~0u, c->r[26] = again, c->r[27] = animation, c->r[28] = file, c->r[29] = pose, c->r[30] = directions, c->r[31] = points;

    const auto float_of = [&](uint64_t v, uint32_t at) { c->r[3] = uint32_t(v >> 32), c->r[4] = (uint32_t)v, call(c, called_at(code + at), code + at); };
    const uint64_t begun = ld64(pose + 24);
    if (ld32(pose) & 0x400) {
        float_of(ld64(pose + 40) - begun, 0x290);
    } else {
        const uint64_t now = ld64(ld32(c->r[13] + uint32_t(int16_t(load_time))) + 248);
        c->r[3] = uint32_t(now >> 32), c->r[4] = (uint32_t)now, c->r[5] = 0, c->r[6] = uint32_t((uint64_t(0x10624DD3) * (ld32(0x800000F8) >> 2)) >> 32) >> 6;
        call(c, called_at(code + 0x240), code + 0x240);
        float_of((uint64_t(c->r[3]) << 32 | c->r[4]) - begun, 0x254);
    }
    const double passed = ppc_muls(ppc_divs(ppc_muls(60, c->f[1].ps0), 1000), number(pose + 76));
    store(pose + 32, passed);
    c->r[3] = again, c->r[4] = pose + 140;
    set(c, 1, passed), set(c, 2, number(times + 4)), set(c, 3, number(times + 8));
    call(c, called_at(code + 0x2C8), code + 0x2C8);
    const double at = c->f[1].ps0;
    stf32(pose + 36, at);
    const float time = (float)to_single(at), stored = number(pose + 36);  // not the same for a very small one

    const uint32_t keys = ld32(animation + 40), textures = ld32(animation + 64), key_count = ld32(animation + 8), texture_count = ld32(animation + 32);
    const auto search = [&](uint32_t list, uint32_t size, uint32_t count, float time) {  // the last one that has begun
        uint32_t n = 0;
        while (n < count && !(number(list + size * n) > time)) n++;
        if (count) c->budget -= 6 * int32_t(n < count ? n : count - 1);
        return n - 1;
    };
    uint32_t key = search(keys, kKey, key_count, time), next = key + 1;
    uint32_t texture = search(textures, 8, texture_count, stored), next_texture = texture + 1;
    if (!again) {
        if ((int32_t)next >= (int32_t)key_count) next = key;
        if ((int32_t)next_texture >= (int32_t)texture_count) next_texture = texture;
    }
    st32(pose + 48, key), st32(pose + 60, texture), st32(pose + 64, next_texture);
    st32(pose + 136, ld32(textures + 8 * texture + 4));
    const double key_time = number(keys + kKey * key), since = ppc_subs(stored, key_time);
    double between;
    if (again && (int32_t)next >= (int32_t)key_count) next = 0, between = ppc_subs(number(times + 8), key_time);
    else between = ppc_subs(number(keys + kKey * next), key_time);
    st32(pose + 52, next);
    store(pose + 56, between == 0 ? 0 : ppc_divs(since, between));

    // from here on it can take long
    const uint32_t had = ld32(pose + 68), n_points = ld32(file + 240), n_directions = ld32(file + 248), n_bytes = ld32(file + 316), n_angles = ld32(file + 320), n_places = ld32(file + 300);
    const bool anew = had == ~0u || (int32_t)had > (int32_t)key;
    bool good = (key < key_count || key == ~0u) && next < key_count && sane(keys + kKey * next) && n_points < 1 << 20 && n_directions < 1 << 20 && n_bytes < 1 << 20 && n_angles < 1 << 20 && n_places < 1 << 20;
    int64_t needs = kHead + 24 * (int64_t(n_points) + n_directions + n_places + n_angles) + 8 * int64_t(n_bytes);
    if (had != key)
        for (uint32_t k = anew ? 0 : had + 1; good && (int32_t)k <= (int32_t)key; k++) good = sane(keys + kKey * k), needs += work_of_key(keys + kKey * k);
    if (good) needs += 36 * (int64_t(ld32(keys + kKey * next + 8)) + ld32(keys + kKey * next + 16) + ld32(keys + kKey * next + 40));
    if (!good || !may_run(c, needs)) return recomp::interpret(c, code + kKeysCode), true;

    const double ratio = number(pose + 56);
    if (had != key) {
        if (anew) {
            if (n_points) copy_words(c, ld32(pose + 80), ld32(file + 340), 12 * n_points, code + 0x498);
            if (n_directions) copy_words(c, ld32(pose + 88), ld32(file + 348), 12 * n_directions, code + 0x4B0);
            if (n_bytes) c->r[3] = ld32(pose + 96), c->r[4] = ld32(file + 416), c->r[5] = n_bytes, call(c, called_at(code + 0x4C8), code + 0x4C8);
            if (n_angles) copy_words(c, ld32(pose + 104), ld32(file + 420), 4 * n_angles, code + 0x4E0);
            if (n_places) copy_words(c, ld32(pose + 112), ld32(file + 400), 24 * n_places, code + 0x4F8);
        }
        for (uint32_t k = anew ? 0 : had + 1; (int32_t)k <= (int32_t)key; k++) change_by_key(c, keys + kKey * k, animation, pose), c->budget -= 352;
    } else if (number(pose + 72) > ratio) {
        st32(pose + 72, 0);
    }
    if (key == next) {
        if (n_points) copy_words(c, points, ld32(pose + 80), 12 * n_points, code + 0x1090);
        if (n_directions) copy_words(c, directions, ld32(pose + 88), 12 * n_directions, code + 0x10A8);
        if (n_angles) copy_words(c, ld32(pose + 108), ld32(pose + 104), 4 * n_angles, code + 0x10C0);
    } else if ((int32_t)key < (int32_t)next) {
        const uint32_t to = keys + kKey * next;
        const auto list = [&](uint32_t which, uint32_t of) { return ld32(animation + of) + 4 * ld32(to + which); };
        const float by = (float)ppc_muls(kStep, ratio);
        if (n_points) copy_words(c, points, ld32(pose + 80), 12 * n_points, code + 0x1110);
        move_points(c, list(4, 44), ld32(to + 8), points, by, false);
        if (n_directions) copy_words(c, directions, ld32(pose + 88), 12 * n_directions, code + 0x119C);
        move_points(c, list(12, 48), ld32(to + 16), directions, by, false);
        const double length = ppc_subs(number(to), number(keys + kKey * key));
        const uint32_t angles = ld32(pose + 108), tangents = (ld32(code + 0x1248) << 16) + uint32_t(int16_t(ld32(code + 0x1258))) + 356;
        if (n_angles) copy_words(c, angles, ld32(pose + 104), 4 * n_angles, code + 0x1240);
        move_angles(c, list(36, 60), ld32(to + 40), angles, tangents, ratio, length);
    }
    st32(pose + 68, key), store(pose + 72, ratio);
    if (ld32(pose) & 8) return recomp::interpret(c, code + kTurnedCode), true;  // it turns to the camera
    return leave();
}

}  // namespace

void pose(Cpu* c) {
    if (c->preempt || !plain_pairs(c) || !can_fuse() || !pose_main(c)) g_own_pose(c);
}

}  // namespace console
