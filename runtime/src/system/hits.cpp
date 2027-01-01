// SPDX-License-Identifier: MPL-2.0
#include "hits.h"

#include <bit>
#include <cmath>

#include "../guest_map.h"
#include "../recomp/interpreter.h"
#include "stack.h"
#include "vectors.h"

namespace console {

PpcFunc g_own_hit_rays = nullptr, g_own_hit_ray = nullptr;
uint32_t g_hit_rays_address = 0, g_hit_ray_address = 0;

namespace {

// a shape of a room: its part of the room's file, its triangles, the ball around it, the next shape
constexpr uint32_t kPart = 8, kCount = 216, kTriangles = 220, kCentre = 240, kNext = 272;
constexpr uint32_t kSides = 88;      // in the part: where the byte 1 says which sides of its triangles can be met
constexpr uint32_t kTriangle = 84;   // three corners, three edges, the direction it looks to
// what is asked: one side only, from where, in which direction, how far (below 0: any distance); the answer: place, direction of the triangle, shape
constexpr uint32_t kOneSided = 0, kFrom = 12, kWay = 24, kPlace = 36, kLooks = 48, kLength = 60, kShape = 68, kAsked = 72;

enum class Way { Level, Down, Up, Other };

V4 get3(uint32_t at) { return {number(at), number(at + 4), number(at + 8), 0}; }

Way way_of(V4 d) {
    if (d[1] == 0) return Way::Level;
    if (d[0] == 0 && d[2] == 0 && d[1] == -1) return Way::Down;
    if (d[0] == 0 && d[2] == 0 && d[1] == 1) return Way::Up;
    return Way::Other;
}
bool has_way(V4 d) { return ppc_madds(d[2], d[2], ppc_madds(d[0], d[0], ppc_muls(d[1], d[1]), 0, 0), 0, 0) != 0; }

struct Ray {
    uint32_t asked;
    V4 from, way;
    bool one_sided;
};

// Whether a ray meets a triangle, and where, if that is nearer than what it has met so far. `frame`: the stack of the game's function;
// `calls`: how many it makes itself. -1: Quick cannot say.
template <typename Math, Way kWay_> FUSED INLINE int meet(const Ray& ray, uint32_t triangle, uint32_t frame, uint32_t& calls) {
    Math m;
    const V4 a = get(triangle), b = get(triangle + 16), c = get(triangle + 20), d = get(triangle + 36), e = get(triangle + 52), f = get(triangle + 68);
    const V4 x = m.sub(ALL(ray.from, 0), LANES(a, b, 0, 3, 6, 6)), y = m.sub(ALL(ray.from, 1), LANES(a, b, 1, 4, 7, 7)), z = m.sub(ALL(ray.from, 2), LANES(a, c, 2, 4, 7, 7));
    const V4 nx = ALL(f, 1), ny = ALL(f, 2), nz = ALL(f, 3), dx = ALL(ray.way, 0), dy = ALL(ray.way, 1), dz = ALL(ray.way, 2);
    const V4 height = m.mul_add(nz, z, m.mul_add(nx, x, m.mul(ny, y)));  // of the start over the triangle
    const V4 over = ALL(height, 0);
    const V4 ex = LANES(d, e, 0, 3, 6, 6), ey = LANES(d, e, 1, 4, 7, 7), ez = LANES(LANES(d, e, 2, 5, 2, 5), f, 0, 1, 4, 4);
    V4 side, cross[3] = {};  // of each edge
    if constexpr (kWay_ == Way::Other) {
        cross[0] = m.mul_sub(dy, ez, m.mul(ey, dz)), cross[1] = -m.mul_sub(dx, ez, m.mul(ex, dz)), cross[2] = -m.mul_sub(dy, ex, m.mul(ey, dx));
        side = m.mul_add(z, cross[2], m.mul_add(x, cross[0], m.mul(y, cross[1])));
    } else if constexpr (kWay_ == Way::Level) {
        const V4 p = m.mul_sub(ex, dz, m.mul(ez, dx)), q = m.mul(-ey, dz), r = m.mul(ey, dx);
        side = m.mul_add(z, r, m.mul_add(x, q, m.mul(y, p)));
    } else {
        side = m.mul_sub(z, ex, m.mul(x, ez));
    }
    V4 facing = ny;
    if constexpr (kWay_ == Way::Level) facing = m.mul_add(nx, dx, m.mul(nz, dz));
    if constexpr (kWay_ == Way::Other) facing = m.mul_add(nz, dz, m.mul_add(nx, dx, m.mul(ny, dy)));
    V4 turned = facing;
    if (!ray.one_sided) turned = m.mul(over, facing), side = m.mul(over, side);
    if (!m.ok()) return -1;

    constexpr bool kOther = kWay_ == Way::Other;
    const auto leave = [&](uint32_t at, int i) {
        const V4 v = {x[i], y[i], z[i], 0};
        put(frame + at + (kOther ? 48 : 0), v, 12);
    };
    const auto leave_cross = [&](uint32_t at, int i) {
        if constexpr (!kOther) return;
        const V4 v = {cross[0][i], cross[1][i], cross[2][i], 0};
        put(frame + at, v, 12), calls++;
    };
    leave(32, 0);
    if (ray.one_sided ? height[0] < 0 : kWay_ == Way::Down ? turned[0] <= 0 : turned[0] >= 0) return 0;
    const auto outside = [](float v) { return kWay_ == Way::Up ? v > 0 : v < 0; };
    leave_cross(44, 0);
    if (outside(side[0])) return 0;
    leave(20, 1), leave_cross(32, 1);
    if (outside(side[1])) return 0;
    leave(8, 2), leave_cross(20, 2);
    if (outside(side[2])) return 0;
    const double against = kWay_ == Way::Down ? -facing[0] : facing[0], h = height[0], far = number(ray.asked + kLength), length = ppc_divs(-h, against);
    if (far >= 0 && length >= far) return 0;
    for (uint32_t i = 0; i < 3; i++) {
        const uint32_t from = ray.asked + kFrom + 4 * i, to = ray.asked + kPlace + 4 * i;
        if constexpr (kOther) {
            const double way = ppc_muls(ray.way[i], length);
            store(frame + 8 + 4 * i, way), store(to, ppc_adds(ray.from[i], way));
        } else if (i == 1 && kWay_ == Way::Down) store(to, ppc_subs(ray.from[1], length));
        else if (i == 1 && kWay_ == Way::Up) store(to, ppc_adds(ray.from[1], length));
        else if (i == 1 || kWay_ != Way::Level) st32(to, ld32(from));
        else store(to, ppc_madds(ray.way[i], length, ray.from[i], 0, 0));
    }
    store(ray.asked + kLength, length);
    for (uint32_t i = 0; i < 3; i++) {
        const uint32_t from = triangle + kTriangle - 12 + 4 * i, to = ray.asked + kLooks + 4 * i;
        if (h >= 0) st32(to, ld32(from));
        else store(to, ppc_muls(-1, number(from)));
    }
    return 1;
}

// a triangle that looks away from a ray that meets one side only
template <Way kWay_> FUSED INLINE bool looks_away(const Ray& ray, uint32_t triangle) {
    const V4 n = get(triangle + 68);
    if constexpr (kWay_ == Way::Down) return n[2] <= 0;
    if constexpr (kWay_ == Way::Up) return n[2] >= 0;
    Quick m;
    const V4 v = m.mul_add(ALL(n, 3), ALL(ray.way, 2), m.mul_add(ALL(n, 1), ALL(ray.way, 0), m.mul(ALL(n, 2), ALL(ray.way, 1))));
    if (m.ok()) return v[0] >= 0;
    return ppc_madds(n[3], ray.way[2], ppc_madds(n[1], ray.way[0], ppc_muls(n[2], ray.way[1]), 0, 0), 0, 0) >= 0;
}

// All triangles of a shape; begin(): before one that the game would call its function for, if something has changed since; met(): after each that
// the ray meets. The number of calls that the game makes.
template <Way kWay_, typename Begin, typename Met> FUSED INLINE uint32_t meet_all(const Ray& ray, uint32_t triangle, uint32_t count, uint32_t stack, Begin begin, Met met) {
    constexpr uint32_t kStack = kWay_ == Way::Other ? 144 : 48;
    uint32_t calls = 0;
    bool begun = false;
    for (const uint32_t end = triangle + kTriangle * count; triangle != end; triangle += kTriangle) {
        if (ray.one_sided && looks_away<kWay_>(ray, triangle)) continue;
        if (!begun) {
            st32(stack - kStack, stack);
            if constexpr (kWay_ == Way::Other) begin();
            begun = true;
        }
        calls++;
        int is = meet<Quick, kWay_>(ray, triangle, stack - kStack, calls);
        if (is < 0) is = meet<Exact, kWay_>(ray, triangle, stack - kStack, calls);
        if (is) met(), begun = false;
    }
    return calls;
}
template <typename Begin, typename Met> FUSED INLINE uint32_t meet_shape(Way way, const Ray& ray, uint32_t triangles, uint32_t count, uint32_t stack, Begin begin, Met met) {
    if (way == Way::Level) return meet_all<Way::Level>(ray, triangles, count, stack, begin, met);
    if (way == Way::Down) return meet_all<Way::Down>(ray, triangles, count, stack, begin, met);
    if (way == Way::Up) return meet_all<Way::Up>(ray, triangles, count, stack, begin, met);
    return meet_all<Way::Other>(ray, triangles, count, stack, begin, met);
}

// what the function for a triangle and a ray of any direction keeps, called at `at`
void keep_for_triangle(const Cpu* c, uint32_t frame, uint32_t at, uint32_t r30, uint32_t r31) {
    st32(frame + 4, at + 4);
    keep(c, frame - 16, frame - 8, 2);
    st32(frame - 36, r31), st32(frame - 40, r30);
}
// PSVECDistance, with the estimate of the root that the console has
double distance(uint32_t a, uint32_t b) {
    const double x = ppc_subs(number(a), number(b)), y = ppc_subs(number(a + 4), number(b + 4)), z = ppc_subs(number(a + 8), number(b + 8));
    const double square = ppc_adds(ppc_madds(x, x, ppc_muls(y, y), 0, 0), ppc_muls(z, z));
    if (square == 0) return square;
    const double root = ppc_frsqrte(square);
    return ppc_muls(square, ppc_muls(ppc_madds(ppc_muls(root, root), square, 3, 1, 1), ppc_muls(root, 0.5)));
}

// hitting many rays at once (what is asked, number of them, filter or 0; f1: half the thickness of a ray): for each the nearest place
FUSED bool all_rays(Cpu* c) {
    constexpr uint32_t kMost = 50, kFrame = 2784, kSaved = 2720;
    constexpr uint32_t kFound = 56, kHalf = 256, kNearest = 456, kLengths = 656, kMiddle = 856, kTheyLook = 1456, kPlaces = 2056;  // on the stack, for each ray
    constexpr uint32_t kFirstCode = 0x138, kFirstLoad = 0x83CD, kShapeCode = 0x148, kFilterCode = 0x160, kNormalizeCode = 0x68C, kTriangleCode = 0x5A4;
    const uint32_t asked = c->r[3], n = c->r[4], filter = c->r[5], code = g_hit_rays_address, first = ld32(code + kFirstCode), before = c->r[1], frame = before - kFrame;
    if (n - 1 >= kMost || first >> 16 != kFirstLoad || !may_run(c, 4000)) return false;
    const auto ends = [&](uint32_t at) { return at + kAsked * n <= frame - 4096 || at >= before; };
    if (!ends(asked)) return false;
    Ray rays[kMost];
    Way ways[kMost];
    alignas(16) float x[kMost + 2], y[kMost + 2], z[kMost + 2], along[kMost + 2], across[kMost + 2];
    alignas(16) float middle_x[kMost + 2], middle_y[kMost + 2], middle_z[kMost + 2], halves[kMost + 2];
    alignas(16) int32_t other[kMost + 2];
    int32_t others = 0;
    const float thick = (float)c->f[1].ps0;
    if (std::bit_cast<uint64_t>((double)thick) != std::bit_cast<uint64_t>(c->f[1].ps0) || thick != thick) return false;
    for (uint32_t i = 0; i < n; i++) {
        Ray& r = rays[i];
        r.asked = asked + kAsked * i, r.from = get3(r.asked + kFrom), r.way = get3(r.asked + kWay);
        others += (other[i] = -((ways[i] = way_of(r.way)) == Way::Other));
        const float length = number(r.asked + kLength);
        x[i] = r.from[0], y[i] = r.from[1], z[i] = r.from[2];
        (ways[i] == Way::Level ? across : along)[i] = length, (ways[i] == Way::Level ? along : across)[i] = thick;
    }
    for (uint32_t i = n; i < (n + 3) / 4 * 4; i++) x[i] = y[i] = z[i] = along[i] = across[i] = middle_x[i] = middle_y[i] = middle_z[i] = halves[i] = 0, other[i] = 0;

    st32(frame, before), st32(before + 4, c->lr);
    keep(c, frame + 2768, frame - 1320, 4);
    for (uint32_t i = 16; i < 32; i++) st32(frame + kSaved - 4 * (32 - i), c->r[i]);
    const uint32_t back = c->lr;
    c->budget -= 2 * PPC_CALL_WORK + n * (22 + 2 * PPC_CALL_WORK);
    for (uint32_t i = 0; i < n; i++) {
        const Ray& r = rays[i];
        const double half = ppc_muls(number(r.asked + kLength), 0.5);
        st32(frame + kNearest + 4 * i, 0xBF800000), st32(frame + kFound + 4 * i, 0), store(frame + kHalf + 4 * i, half);
        float middle[3];
        for (int k = 0; k < 3; k++) store(frame + kMiddle + 12 * i + 4 * k, middle[k] = (float)ppc_adds(r.from[k], ppc_muls(r.way[k], half)));
        middle_x[i] = middle[0], middle_y[i] = middle[1], middle_z[i] = middle[2], halves[i] = (float)half;
        st32(r.asked + kShape, 0);
    }
    const auto leave = [&](uint32_t answer) {
        c->r[3] = answer;
        give_back(c, frame + 2768, frame - 1320, 4);
        for (uint32_t i = 16; i < 32; i++) c->r[i] = ld32(frame + kSaved - 4 * (32 - i));
        c->budget -= PPC_CALL_WORK;
        c->r[1] = before, c->lr = back;
        return true;
    };
    if (!has_way(rays[0].way)) return leave(0);

    c->r[1] = frame;
    c->r[16] = 0, c->r[17] = frame + kNearest + 4 * n, c->r[18] = frame + kFound + 4 * n, c->r[19] = asked + kAsked * n, c->r[20] = frame + kHalf + 4 * n;
    c->r[21] = c->r[22] = frame + kMiddle + 12 * n, c->r[23] = n, c->r[26] = asked, c->r[27] = n, c->r[28] = filter;
    c->f[28].ps0 = c->f[1].ps0, set(c, 29, 0), set(c, 30, -1), set(c, 31, 1);
    uint32_t shape = ld32(c->r[13] + uint32_t(int16_t(first))), last[4] = {};  // the last ray of each way, from 1
    for (uint32_t i = 0; i < n; i++) last[(int)ways[i]] = i + 1;
    while (shape) {
        const uint32_t count = int16_t(ld16(shape + kCount)) > 0 ? ld16(shape + kCount) : 0;
        const int64_t needs = 4000 + n * int64_t(295 + 40 + count * 80);
        c->budget -= 323;
        c->r[30] = shape;
        if (filter) {
            c->r[3] = asked, c->r[4] = shape, c->r[12] = c->ctr = filter;
            call(c, filter, code + kFilterCode);
            if (!may_run(c, needs)) return recomp::interpret(c, code + kFilterCode + 4), true;
        } else if (!may_run(c, needs)) {
            return recomp::interpret(c, code + kShapeCode), true;
        }
        uint32_t work = 0;
        if (!filter || c->r[3]) {
            const bool one_sided = ld8(ld32(ld32(shape + kPart) + kSides) + 1) == 1;
            const uint32_t triangles = ld32(shape + kTriangles);
            const V4 centre = get(shape + kCentre), radius = ALL(centre, 3);
            for (uint32_t g = 0; g < n; g += 4) {
                const auto all = [&](const float* v) { V4 w; std::memcpy(&w, v + g, 16); return w; };
                Quick m;
                const V4 dy = m.sub(ALL(centre, 1), all(y)), dz = m.sub(ALL(centre, 2), all(z)), dx = m.sub(ALL(centre, 0), all(x));
                const V4 wide = m.add(all(across), radius), high = m.add(all(along), radius);
                const V4 away = m.mul_add(dx, dx, m.mul(dz, dz)), most = m.mul(wide, wide);
                I4 miss = (I4)(away > most) | (I4)((V4)((I4)dy & 0x7FFFFFFF) > high);
                if (others) {
                    // The game compares a root with its own error in the sixth digit: here only what is clearly too far.
                    I4 is_other;
                    std::memcpy(&is_other, other + g, 16);
                    const V4 ex = m.sub(all(middle_x), ALL(centre, 0)), ey = m.sub(all(middle_y), ALL(centre, 1)), ez = m.sub(all(middle_z), ALL(centre, 2)), reach = m.add(radius, all(halves));
                    const V4 far = m.mul_add(ez, ez, m.mul_add(ex, ex, m.mul(ey, ey)));
                    miss = (miss & ~is_other) | ((I4)(far > m.mul(reach, reach) * 1.02f) & (I4)(far < 0x1p100f) & is_other);
                }
                const bool sure = m.ok();
                if (sure && everywhere(miss)) continue;
                for (uint32_t i = g; i < n && i < g + 4; i++) {
                    Ray& ray = rays[i];
                    if (sure && miss[i - g]) continue;
                    if (ways[i] == Way::Other) {
                        if (distance(frame + kMiddle + 12 * i, shape + kCentre) > ppc_adds(centre[3], halves[i])) continue;
                    } else if (!sure) {
                        const double ex = ppc_subs(centre[0], x[i]), ey = ppc_subs(centre[1], y[i]), ez = ppc_subs(centre[2], z[i]);
                        const double w = ppc_adds(across[i], centre[3]), h = ppc_adds(along[i], centre[3]);
                        if (ppc_madds(ex, ex, ppc_muls(ez, ez), 0, 0) > ppc_muls(w, w) || fabs(ey) > h) continue;
                    }
                    ray.one_sided = one_sided;
                    st32(ray.asked + kOneSided, one_sided);
                    const uint32_t calls = meet_shape(ways[i], ray, triangles, count, frame, [&] { keep_for_triangle(c, frame, code + kTriangleCode, shape, i); }, [&] {
                        const float nearest = number(frame + kNearest + 4 * i), length = number(ray.asked + kLength);
                        if (!(nearest < 0) && !(nearest > length)) return;
                        copy(frame + kPlaces + 12 * i, ray.asked + kPlace, 12), copy(frame + kTheyLook + 12 * i, ray.asked + kLooks, 12);
                        st32(frame + kNearest + 4 * i, ld32(ray.asked + kLength)), st32(frame + kLengths + 4 * i, ld32(ray.asked + kLength));
                        st32(frame + kFound + 4 * i, shape);
                    });
                    (ways[i] == Way::Level ? across : along)[i] = number(ray.asked + kLength);
                    c->r[16] = triangles + kTriangle * count, c->r[17] = count;
                    work += count * (ways[i] == Way::Level || ways[i] == Way::Other ? 47 : 39) + calls * PPC_CALL_WORK;
                }
            }
            for (int w = 0; w < 3; w++) {  // the distances from the last ray of each way stay on the stack
                if (!last[w]) continue;
                const uint32_t i = last[w] - 1, at = frame + (w == 0 ? 32 : w == 1 ? 20 : 8);
                store(at, ppc_subs(centre[0], x[i])), store(at + 4, ppc_subs(centre[1], y[i])), store(at + 8, ppc_subs(centre[2], z[i]));
            }
            c->r[18] = frame + kHalf + 4 * n, c->r[19] = frame + kMiddle + 12 * n, c->r[20] = frame + kFound + 4 * n, c->r[21] = frame + kTheyLook + 12 * n;
            c->r[22] = frame + kPlaces + 12 * n, c->r[23] = frame + kLengths + 4 * n, c->r[24] = frame + kNearest + 4 * n, c->r[25] = one_sided;
            c->r[29] = asked + kAsked * n, c->r[31] = n;
            work += 295 * n - others * PPC_CALL_WORK;
        }
        c->budget -= (int32_t)work;
        shape = ld32(shape + kNext);
    }
    uint32_t answer = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t found = ld32(frame + kFound + 4 * i), to = rays[i].asked;
        st32(to + kShape, found);
        if (!found) continue;
        answer = found;
        c->r[3] = frame + kTheyLook + 12 * i, c->r[4] = frame + 44;
        call(c, called_at(code + kNormalizeCode), code + kNormalizeCode);
        st32(to + kLength, ld32(frame + kLengths + 4 * i));
        copy(to + kPlace, frame + kPlaces + 12 * i, 12), copy(to + kLooks, frame + 44, 12);
    }
    c->budget -= 30 * (int32_t)n;
    return leave(answer);
}

// hitCheckVecFilter (what is asked, filter or 0): the nearest place that one ray meets, in r3 the shape
FUSED bool one_ray(Cpu* c) {
    constexpr uint32_t kFrame = 144, kSaved = 96, kMiddle = 8, kUnit = 20, kTheyLook = 32, kPlaces = 44;  // on the stack
    constexpr uint32_t kFirstCode = 0x8C, kFirstLoad = 0x83ED, kNormalizeCode = 0x640;
    struct Loop { uint32_t code, filter, root, shape, triangle; };  // of each way: where it begins, its calls; instructions in its jumps back
    static constexpr Loop kLoops[] = {{0xC0, 0xD8, 0x114, 85, 44}, {0x23C, 0x254, 0x290, 77, 36}, {0x38C, 0x3A4, 0x3E0, 77, 36}, {0x4D4, 0x4EC, 0x528, 85, 44}};
    constexpr uint32_t kTriangleCode = 0x5B0;
    const uint32_t asked = c->r[3], filter = c->r[4], code = g_hit_ray_address, first = ld32(code + kFirstCode), before = c->r[1], frame = before - kFrame, back = c->lr;
    if (first >> 16 != kFirstLoad || !may_run(c, 4000) || (asked + kAsked > frame - 64 && asked < before)) return false;
    Ray ray = {asked, get3(asked + kFrom), get3(asked + kWay), false};
    const Way way = way_of(ray.way);
    const Loop& loop = kLoops[(int)way];

    st32(frame, before), st32(before + 4, back);
    keep(c, frame + 128, frame + 136, 3);
    for (uint32_t i = 24; i < 32; i++) st32(frame + kSaved - 4 * (32 - i), c->r[i]);
    c->budget -= 2 * PPC_CALL_WORK;
    const auto leave = [&](uint32_t answer) {
        c->r[3] = answer;
        give_back(c, frame + 128, frame + 136, 3);
        for (uint32_t i = 24; i < 32; i++) c->r[i] = ld32(frame + kSaved - 4 * (32 - i));
        c->budget -= PPC_CALL_WORK;
        c->r[1] = before, c->lr = back;
        return true;
    };
    if (!has_way(ray.way)) return leave(0);

    const double half = ppc_muls(number(asked + kLength), 0.5);
    double middle[3];
    for (int k = 0; k < 3; k++) store(frame + kMiddle + 4 * k, middle[k] = ppc_adds(ray.from[k], ppc_muls(ray.way[k], half)));
    c->r[1] = frame, c->r[26] = way == Way::Other, c->r[27] = way != Way::Other, c->r[28] = asked, c->r[29] = filter, c->r[30] = 0;
    set(c, 29, half), set(c, 30, -1), set(c, 31, 0);
    for (uint32_t shape = ld32(c->r[13] + uint32_t(int16_t(first))); shape; shape = ld32(shape + kNext)) {
        const uint32_t count = int16_t(ld16(shape + kCount)) > 0 ? ld16(shape + kCount) : 0;
        const int64_t needs = 8000 + count * int64_t(loop.triangle + 4 * PPC_CALL_WORK);
        c->budget -= (int32_t)loop.shape;
        c->r[31] = shape;
        if (filter) {
            c->r[3] = asked, c->r[4] = shape, c->r[12] = c->ctr = filter;
            call(c, filter, code + loop.filter);
            if (!may_run(c, needs)) return recomp::interpret(c, code + loop.filter + 4), true;
        } else if (!may_run(c, needs)) {
            return recomp::interpret(c, code + loop.code), true;
        }
        if (filter && !c->r[3]) continue;
        const double y = ppc_subs(middle[1], number(shape + kCentre + 4)), x = ppc_subs(middle[0], number(shape + kCentre)), z = ppc_subs(middle[2], number(shape + kCentre + 8));
        c->f[1].ps0 = ppc_madds(z, z, ppc_madds(x, x, ppc_muls(y, y), 0, 0), 0, 0);
        call(c, called_at(code + loop.root), code + loop.root);
        if (to_single(c->f[1].ps0) > ppc_adds(half, number(shape + kCentre + 12))) continue;
        ray.one_sided = ld8(ld32(ld32(shape + kPart) + kSides) + 1) == 1;
        st32(asked + kOneSided, ray.one_sided);
        const uint32_t triangles = ld32(shape + kTriangles);
        const uint32_t calls = meet_shape(way, ray, triangles, count, frame, [&] { keep_for_triangle(c, frame, code + kTriangleCode, c->r[30], shape); }, [&] {
            const float nearest = (float)c->f[30].ps0, length = number(asked + kLength);
            if (!(nearest < 0) && !(nearest > length)) return;
            copy(frame + kPlaces, asked + kPlace, 12), copy(frame + kTheyLook, asked + kLooks, 12);
            set(c, 30, length), c->r[30] = shape;
        });
        c->r[24] = count, c->r[25] = triangles + kTriangle * count;
        c->budget -= int32_t(count * loop.triangle + calls * PPC_CALL_WORK);
    }
    const uint32_t found = c->r[30];
    if (!found) return leave(0);
    c->r[3] = frame + kTheyLook, c->r[4] = frame + kUnit;
    call(c, called_at(code + kNormalizeCode), code + kNormalizeCode);
    store(asked + kLength, c->f[30].ps0), copy(asked + kPlace, frame + kPlaces, 12), copy(asked + kLooks, frame + kUnit, 12);
    return leave(found);
}

}  // namespace

void hit_ray(Cpu* c) {
    if (c->preempt || !plain_pairs(c) || !can_fuse() || !one_ray(c)) g_own_hit_ray(c);
}
void hit_rays(Cpu* c) {
    if (c->preempt || !plain_pairs(c) || !can_fuse() || !all_rays(c)) g_own_hit_rays(c);
}

}  // namespace console
