// SPDX-License-Identifier: MPL-2.0
#include "health_bars.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

#include "../gx/parser.h"
#include "../gx/regs.h"
#include "../guest_map.h"
#include "rate.h"
#include "runtime.h"

namespace health_bars {
namespace {

constexpr uint32_t kEntrySize = 0x748, kFlags = 8, kMoreFlags = 0xC, kPosition = 0x2A0, kDrawFlags = 0x46C, kKind = 0x49C, kMostHp = 0x4EC, kHp = 0x4F0, kWork = 0x510;
constexpr uint32_t kThere = 1, kGone = 0x40000000, kUnseen = 0x20, kNotDrawn = 0x20000, kLastHit = 0x10000;
constexpr uint32_t kView = 0x54, kProjection = 0x94, kCamera3d = 5, kHeld = 0x35;  // kHeld: how many scenes hold the player
constexpr int kEndless = 99;    // HP of what cannot be beaten
constexpr int kScene = 45;      // pictures; flipping and being hit hold the player for less
constexpr float kLowest = -0.96f;  // a bar stays in the picture when its enemy stands at the lower edge
constexpr float kElsewhere = 40;  // the way in a step: more is another place
constexpr float kFollow = 1 / 20.f;  // of a whole bar, a picture

struct Range { uint16_t first, last; };
constexpr Range kBosses[] = {{270, 273}, {280, 280}, {282, 282}, {284, 284}, {286, 286}, {289, 289}, {292, 292}, {295, 296}, {300, 300}, {304, 305}, {309, 309},
                             {313, 319}, {324, 327}, {330, 333}, {338, 437}};
// What enemies throw, their loose parts and copies, blocks and traps
constexpr Range kThings[] = {{17, 17}, {40, 40}, {42, 42}, {44, 44}, {46, 46}, {48, 48}, {50, 50}, {52, 52}, {54, 54}, {56, 56}, {58, 58}, {60, 60}, {62, 62}, {65, 65}, {68, 68},
                             {70, 70}, {72, 72}, {74, 74}, {76, 76}, {79, 79}, {81, 81}, {103, 103}, {105, 105}, {107, 107}, {110, 110}, {112, 112}, {116, 116}, {118, 118},
                             {120, 120}, {127, 127}, {129, 129}, {131, 131}, {133, 133}, {143, 143}, {145, 145}, {147, 147}, {149, 149}, {151, 151}, {153, 153}, {155, 155},
                             {180, 180}, {195, 195}, {197, 197}, {199, 199}, {206, 206}, {208, 208}, {210, 210}, {212, 213}, {215, 216}, {218, 219}, {221, 222}, {231, 231},
                             {236, 236}, {238, 238}, {240, 240}, {242, 242}, {244, 244}, {262, 267}, {274, 279}, {281, 281}, {283, 283}, {285, 285}, {287, 288}, {290, 291},
                             {293, 294}, {297, 299}, {301, 303}, {306, 308}, {310, 312}, {320, 323}, {328, 329}, {334, 337}, {438, 439}, {441, 441}, {443, 443}, {445, 445},
                             {447, 447}, {449, 449}, {452, 452}, {463, 463}, {475, 475}, {478, 478}, {481, 481}, {489, 489}, {491, 491}, {494, 494}, {505, 505}, {511, 514},
                             {518, 518}};
template <size_t N> bool in(const Range (&ranges)[N], uint32_t kind) {
    return std::any_of(ranges, ranges + N, [&](const Range& r) { return kind >= r.first && kind <= r.last; });
}

float number(uint32_t address) { return std::bit_cast<float>(ld32(address)); }

Health counted(uint32_t npc, uint32_t kind) {  // some bosses count hits instead
    const auto work = [&](uint32_t i) { return (int)ld32(npc + kWork + 4 * i); };
    switch (kind) {
    case 280: case 284: return {ld32(npc + 0x10) & kLastHit ? 0 : 6 - work(3), 6};  // Mimi as a spider
    case 313: return {work(3), 9};    // Fracktail
    case 314: return {work(3), 30};   // Wracktail
    case 317: return {work(0) == 1 && work(1) == 0 ? 3 - work(7) : 0, 3};  // Big Blooper, only while he is up
    default: return {(int)ld32(npc + kHp), (int)ld32(npc + kMostHp)};
    }
}

struct Commands {
    std::vector<uint8_t> bytes;
    void u8(uint32_t v) { bytes.push_back((uint8_t)v); }
    void u16(uint32_t v) { u8(v >> 8), u8(v); }
    void u32(uint32_t v) { u16(v >> 16), u16(v); }
    void bp(uint32_t reg, uint32_t v) { u8(0x61), u32(reg << 24 | v); }
    void cp(uint32_t reg, uint32_t v) { u8(0x08), u8(reg), u32(v); }
    void xf(uint32_t at, std::initializer_list<uint32_t> v) { u8(0x10), u16((uint32_t)v.size() - 1), u16(at); for (uint32_t w : v) u32(w); }
};

// Plain colours laid over the picture; positions are those of the picture from -1 to 1. The viewport is the one that is set.
void set_state(Commands& c) {
    using namespace gx;
    constexpr uint32_t one = 0x3F800000, half = 0x3F000000;
    c.bp(bp::kGenMode, 0x10), c.bp(bp::kTevOrder, 0), c.bp(bp::kTevColorIn, 0x08FFFA), c.bp(bp::kTevColorIn + 1, 0x08FFD0);
    c.bp(bp::kTevSwapAndConstants, 0x4), c.bp(bp::kTevSwapAndConstants + 1, 0xE), c.bp(bp::kIndirectStage, 0);
    c.bp(bp::kAlphaTest, 0x3F0000), c.bp(bp::kFog + 3, 0), c.bp(bp::kDepthTexture, 0), c.bp(bp::kDepthMode, 0), c.bp(bp::kBlendMode, 0x4A9);
    c.bp(bp::kScissorTopLeft, 342 << 12 | 342), c.bp(bp::kScissorBottomRight, (342 + 639) << 12 | (342 + 527)), c.bp(bp::kScissorOffset, 171 << 10 | 171);
    c.xf(xf::kMatrices, {one, 0, 0, 0, 0, one, 0, 0, 0, 0, one, 0}), c.xf(xf::kColorCount, {1}), c.xf(xf::kColorControl, {1}), c.xf(xf::kAlphaControl, {1});
    c.xf(xf::kMatrixIndex0, {0}), c.xf(xf::kProjection, {one, 0, one, 0, 0, half | 0x80000000, 1}), c.xf(xf::kTexGenCount, {0});
    c.cp(cp::kMatrixIndex0, 0), c.cp(cp::kVertexParts0, 0x2200), c.cp(cp::kVertexParts1, 0);
    c.cp(cp::kFormatA + 7, 0x40016009), c.cp(cp::kFormatB + 7, 0x80000000), c.cp(cp::kFormatC + 7, 0);
}

std::array<float, 535> g_shown;  // of each enemy; follows what it has
using Spot = std::array<float, 3>;
struct Way {
    uint32_t step = 0;  // the last one it was drawn in
    Spot now{}, before{};
};
std::array<Way, 535> g_ways;     // of each enemy, as the camera sees it
uint32_t g_step = 0;
int g_scene = 0;                 // so many pictures the player has been held

}  // namespace

bool is_boss(uint32_t kind) { return in(kBosses, kind); }
Health health(uint32_t npc) {
    const uint32_t flags = ld32(npc + kFlags), kind = ld32(npc + kKind);
    if (!(flags & kThere) || flags & kGone || ld32(npc + kMoreFlags) & kUnseen || ld32(npc + kDrawFlags) & kNotDrawn) return {};
    const Health hp = counted(npc, kind);
    return hp.now <= 0 || hp.most <= 1 || (!is_boss(kind) && (hp.most >= kEndless || in(kThings, kind))) ? Health{} : hp;
}

const std::vector<uint8_t>& commands(const Where& where) {
    static Commands c;
    c.bytes.clear();
    const bool again = rate::again();
    if (!again) g_step++, g_scene = ld8(where.player + kHeld) ? g_scene + 1 : 0;
    const uint32_t npcs = ld32(where.npcs), camera = ld32(where.cameras + 4 * kCamera3d);
    if (g_scene > kScene || !npcs || !camera) return c.bytes;
    struct Quad { float x0, y0, x1, y1; uint32_t color; };
    static std::vector<Quad> quads;
    quads.clear();
    float view[12], projection[16];
    for (uint32_t i = 0; i < 12; i++) view[i] = number(camera + kView + 4 * i);
    for (uint32_t i = 0; i < 16; i++) projection[i] = number(camera + kProjection + 4 * i);

    const uint32_t count = std::min<uint32_t>(ld32(npcs + 4), g_shown.size());
    for (uint32_t i = 0, npc = ld32(npcs + 8); i < count; i++, npc += kEntrySize) {
        const Health hp = health(npc);
        if (hp.now <= 0) continue;
        const bool boss = is_boss(ld32(npc + kKind));
        const float now = std::min(1.f, (float)hp.now / (float)hp.most);
        float& shown = g_shown[i];
        shown = shown < now ? now : std::max(now, shown - (again ? 0 : kFollow));

        float p[3];
        Spot at;  // as the camera sees it
        for (int k = 0; k < 3; k++) p[k] = number(npc + kPosition + 4 * k);
        for (int k = 0; k < 3; k++) at[k] = view[4 * k] * p[0] + view[4 * k + 1] * p[1] + view[4 * k + 2] * p[2] + view[4 * k + 3];
        // on its way with the enemy, which rate.cpp draws moving
        if (Way& way = g_ways[i]; way.step != g_step) way = {g_step, at, way.step + 1 == g_step ? way.now : at};
        for (int k = 0; k < 3; k++)
            if (std::fabs(at[k] - g_ways[i].before[k]) > kElsewhere) g_ways[i].before = at;
        if (const float left = rate::left(); left != 0)
            for (int k = 0; k < 3; k++) at[k] -= (at[k] - g_ways[i].before[k]) * left;
        const auto seen = [&](int row, float x, float y) { return projection[4 * row] * x + projection[4 * row + 1] * y + projection[4 * row + 2] * at[2] + projection[4 * row + 3]; };
        const float w = seen(3, at[0], at[1]);
        if (!(w > 0) || std::fabs(seen(2, at[0], at[1])) > w) continue;
        const float wide = boss ? 90 : 44, high = boss ? 9 : 6, edge = 1.25f, left = at[0] - wide / 2;
        float top = at[1] - 6;
        const float lowest = seen(1, left, top - high) / w, unit = projection[5] / w;  // of the picture's height, for 1 up
        if (lowest < kLowest && unit > 0) top += (kLowest - lowest) / unit;
        const auto quad = [&](float x0, float y0, float x1, float y1, uint32_t color) {
            quads.push_back({seen(0, x0, y0) / w, seen(1, x0, y0) / w, seen(0, x1, y1) / w, seen(1, x1, y1) / w, color});
        };
        const uint32_t color = now > .5f ? 0x4CC85AFF : now > .25f ? 0xF5C52EFF : 0xE8453CFF;
        quad(left, top, left + wide, top - high, 0x141414FF);
        quad(left + edge, top - edge, left + wide - edge, top - high + edge, 0x5A5A5AFF);
        quad(left + edge, top - edge, left + edge + (wide - 2 * edge) * shown, top - high + edge, 0xFFFFFFFF);
        quad(left + edge, top - edge, left + edge + (wide - 2 * edge) * now, top - high + edge, color);
    }
    if (quads.empty()) return c.bytes;
    c.u8(gx::kKeepRegisters);
    set_state(c);
    c.u8(0x80 | 7), c.u16((uint32_t)quads.size() * 4);
    const auto corner = [&](float x, float y, uint32_t color) { c.u32(std::bit_cast<uint32_t>(x)), c.u32(std::bit_cast<uint32_t>(y)), c.u32(0), c.u32(color); };
    for (const Quad& q : quads) corner(q.x0, q.y0, q.color), corner(q.x1, q.y0, q.color), corner(q.x1, q.y1, q.color), corner(q.x0, q.y1, q.color);
    c.u8(gx::kRestoreRegisters);
    return c.bytes;
}

}  // namespace health_bars
