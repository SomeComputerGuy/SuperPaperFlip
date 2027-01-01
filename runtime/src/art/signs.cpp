// SPDX-License-Identifier: MPL-2.0
#include "signs.h"

#include <algorithm>
#include <cmath>

#include "../recomp/wii_program.h"
#include "bytes.h"

namespace art {

namespace {
// The part of a picture from left, top to right, bottom (0 to 1) with its corners rounded by this part of its height
struct Cut { float left = 0, top = 0, right = 1, bottom = 1, round = 0; };

// What each sign is: a figure of a/, or with a room before it a picture of that room's file.
struct Source { const char *room, *name; Cut cut; };
constexpr Source kSources[kFirstHead] = {
    {"he1_01", "hei_1_door_1", {}},                                  // Door
    {"mac_02", "mac_kanban", {0, 0, 0.4922f, 0.336f, 0.15f}},        // Shop: the board over the item shops
    {nullptr, "n_machi_dearle", {}},                                 // People: Merlon
    {nullptr, "MOBJ_at_sui_b", {}},                                  // Places
    {nullptr, "MOBJ_thako", {}},                                     // Things
    {nullptr, "MOBJ_save_block", {}}};                               // Save
// and those of the services, which are the boards over their doors in Flipside, and of the places
constexpr Source kMore[] = {
    {"mac_02", "mac_kanban", {0.5078f, 0.344f, 1, 0.664f, 0.15f}},   // Inn: a bed
    {"mac_02", "mac_kanban", {0.5078f, 0, 1, 0.336f, 0.15f}},        // Fortune: a crystal ball
    {"mac_02", "mac_kanban", {0, 0.344f, 0.4922f, 0.664f, 0.15f}},   // Cards
    {"mac_02", "mac_kanban", {0, 0.672f, 0.4922f, 1, 0.15f}},        // Cook: a pot
    {"mac_02", "mac_kanban", {0.5078f, 0.672f, 1, 1, 0.15f}},        // Bar: a mug
    {nullptr, "MOBJ_eria_block", {}}, {nullptr, "MOBJ_zyo", {}}, {nullptr, "MOBJ_hip_kui", {}}, {nullptr, "MOBJ_hunmer_block_lv1", {}}, {nullptr, "MOBJ_BlueJumpStand", {}}, {nullptr, "MOBJ_jump_kumo", {}}};
static_assert(std::size(kMore) == kSigns - (size_t)Sign::Inn);

constexpr int kFiner = 4, kMostWide = 3 * kSignTall;  // pieces of a pixel on a side

struct Colour {
    float c[4] = {};  // multiplied with the alpha
    void over(const Colour& o) {
        for (int i = 0; i < 4; i++) c[i] = o.c[i] + c[i] * (1 - o.c[3]);
    }
};

Colour sample(const Picture& p, float u, float v) {
    u -= 0.5f, v -= 0.5f;
    const int x = (int)std::floor(u), y = (int)std::floor(v);
    Colour out;
    for (int k = 0; k < 4; k++) {
        const int px = std::clamp(x + (k & 1), 0, p.w - 1), py = std::clamp(y + (k >> 1), 0, p.h - 1);
        const float share = (k & 1 ? u - (float)x : 1 - u + (float)x) * (k >> 1 ? v - (float)y : 1 - v + (float)y);
        const uint32_t from = p.pixels[(size_t)py * (size_t)p.w + (size_t)px];
        const float a = (float)(from >> 24) / 255 * share;
        for (int i = 0; i < 3; i++) out.c[i] += (float)(from >> 8 * i & 0xFF) / 255 * a;
        out.c[3] += a;
    }
    return out;
}

// what is left without the empty rows and columns around it
Picture trimmed(const Picture& p) {
    int left = p.w, top = p.h, right = 0, bottom = 0;
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++)
            if (p.pixels[(size_t)y * (size_t)p.w + (size_t)x] >> 24 > 8) left = std::min(left, x), right = std::max(right, x + 1), top = std::min(top, y), bottom = std::max(bottom, y + 1);
    Picture out;
    if (left >= right) return out;
    out.w = right - left, out.h = bottom - top;
    for (int y = top; y < bottom; y++) out.pixels.insert(out.pixels.end(), p.pixels.begin() + y * p.w + left, p.pixels.begin() + y * p.w + right);
    return out;
}

// A picture of a room's file (map/<room>.bin) by the name it has there. Empty: it isn't there, or damaged.
Picture room_picture(disc::Partition& disc, const std::string& room, const std::string& name, const Larger& larger) {
    std::vector<uint8_t> packed, files;
    std::string error;
    if (!disc.file("map/" + room + ".bin", packed) || !wii::unpack_lz(packed, files, error)) return {};
    const Bytes map = packed_file(Bytes(files), "./dvd/map/" + room + "/map.dat"), pictures_of = packed_file(Bytes(files), "./dvd/map/" + room + "/texture.tpl");
    const uint32_t size = map.u32(4), chunks = 0x20 + size + 4 * map.u32(8), count = map.u32(12);
    if (!map.has(0x20, size) || !map.has(chunks, count, 8)) return {};
    const Bytes data = map.part(0x20, size);
    for (uint32_t i = 0; i < count; i++) {
        if (map.name(chunks + 8 * count + map.u32(chunks + 8 * i + 4), 32) != "texture_table") continue;
        const uint32_t table = map.u32(chunks + 8 * i), names = std::min(data.u32(table), pictures(pictures_of));
        for (uint32_t k = 0; k < names; k++) {
            if (data.name(data.u32(table + 4 + 4 * k), 64) != name) continue;
            Picture p;
            return picture(pictures_of, k, larger, 4, p) ? p : Picture();
        }
    }
    return {};
}

Picture part_of(const Picture& p, const Cut& cut) {
    if (p.pixels.empty()) return {};
    Picture out;
    const int left = (int)std::lround(cut.left * (float)p.w), top = (int)std::lround(cut.top * (float)p.h);
    out.w = (int)std::lround(cut.right * (float)p.w) - left, out.h = (int)std::lround(cut.bottom * (float)p.h) - top;
    const float r = cut.round * (float)out.h;
    for (int y = 0; y < out.h; y++)
        for (int x = 0; x < out.w; x++) {
            const uint32_t from = p.pixels[(size_t)(y + top) * (size_t)p.w + (size_t)(x + left)];
            const float dx = std::max({r - (float)x - 0.5f, (float)x + 0.5f - (float)out.w + r, 0.0f}), dy = std::max({r - (float)y - 0.5f, (float)y + 0.5f - (float)out.h + r, 0.0f});
            const float in = std::clamp(r + 0.5f - std::hypot(dx, dy), 0.0f, 1.0f);
            out.pixels.push_back((from & 0xFFFFFF) | (uint32_t)std::lround((float)(from >> 24) * in) << 24);
        }
    return trimmed(out);
}

}  // namespace

Picture flattened(const std::vector<Corner>& corners, const Picture& sheet, const Box& box, int tall) {
    Picture out;
    if (box.empty() || sheet.pixels.empty()) return out;
    const float scale = (float)tall / (box.top - box.bottom), fine = scale * kFiner;
    out.h = tall, out.w = std::clamp((int)std::ceil((box.right - box.left) * scale), 1, kMostWide);
    const int w = out.w * kFiner, h = out.h * kFiner;
    std::vector<Colour> all((size_t)w * (size_t)h);
    for (size_t i = 0; i + 2 < corners.size(); i += 3) {
        const Corner* const t = &corners[i];
        float x[3], y[3];
        for (int k = 0; k < 3; k++) x[k] = (t[k].x - box.left) * fine, y[k] = (box.top - t[k].y) * fine;
        const float area = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
        if (!area) continue;
        const auto [left, right] = std::minmax({x[0], x[1], x[2]});
        const auto [top, bottom] = std::minmax({y[0], y[1], y[2]});
        for (int py = std::max(0, (int)top); py < h && (float)py <= bottom; py++)
            for (int px = std::max(0, (int)left); px < w && (float)px <= right; px++) {
                const float dx = (float)px + 0.5f - x[0], dy = (float)py + 0.5f - y[0];
                const float b = (dx * (y[2] - y[0]) - dy * (x[2] - x[0])) / area, c = ((x[1] - x[0]) * dy - (y[1] - y[0]) * dx) / area, a = 1 - b - c;
                if (a < 0 || b < 0 || c < 0) continue;
                Colour from = sample(sheet, a * t[0].u + b * t[1].u + c * t[2].u, a * t[0].v + b * t[1].v + c * t[2].v);
                const auto tint = [&](int n) { return (a * (float)(t[0].colour >> 8 * n & 0xFF) + b * (float)(t[1].colour >> 8 * n & 0xFF) + c * (float)(t[2].colour >> 8 * n & 0xFF)) / 255; };
                const float alpha = tint(3);
                for (int n = 0; n < 3; n++) from.c[n] *= tint(n) * alpha;
                from.c[3] *= alpha;
                all[(size_t)py * (size_t)w + (size_t)px].over(from);
            }
    }
    out.pixels.resize((size_t)out.w * (size_t)out.h);
    for (int y = 0; y < out.h; y++)
        for (int x = 0; x < out.w; x++) {
            float sum[4] = {};
            for (int k = 0; k < kFiner * kFiner; k++)
                for (int n = 0; n < 4; n++) sum[n] += all[(size_t)(y * kFiner + k / kFiner) * (size_t)w + (size_t)(x * kFiner + k % kFiner)].c[n];
            uint32_t to = (uint32_t)std::lround(sum[3] / (kFiner * kFiner) * 255) << 24;
            for (int n = 0; n < 3 && sum[3] > 0; n++) to |= (uint32_t)std::lround(std::min(1.0f, sum[n] / sum[3]) * 255) << 8 * n;
            out.pixels[(size_t)y * (size_t)out.w + (size_t)x] = to;
        }
    return trimmed(out);
}

Picture figure_sign(disc::Partition& disc, const std::string& name, const std::string& motion, int tall, const Larger& larger) {
    std::vector<uint8_t> file, textures;
    if (!disc.file("a/" + name, file) || !disc.file("a/" + Figure::texture_file(Bytes(file)) + "-", textures)) return {};
    const auto figure = Figure::read(Bytes(file));
    if (!figure || figure->motions().empty()) return {};
    const int which = motion.empty() ? 0 : figure->motion(motion);
    if (which < 0) return {};
    Box box;
    Picture sheet;
    const float at = figure->motions()[(size_t)which].from;
    if (!figure->prepare(Bytes(textures), {which}, 1, box, sheet, larger, 4) || !figure->pose(which, at)) return {};
    std::vector<Corner> corners;
    figure->pieces(corners);
    return flattened(corners, sheet, figure->seen(), tall);
}

Signs read_signs(disc::Partition& disc, const Larger& larger) {
    Signs all;
    // most of those of the rooms are parts of one picture
    std::string room, name;
    Picture whole;
    const auto read = [&](const Source& from) {
        if (!from.room) return figure_sign(disc, from.name, "", kSignTall, larger);
        if (room != from.room || name != from.name) room = from.room, name = from.name, whole = room_picture(disc, room, name, larger);
        return part_of(whole, from.cut);
    };
    for (size_t i = 0; i < kFirstHead; i++) all[i] = read(kSources[i]);
    for (size_t i = 0; i < std::size(kMore); i++) all[(size_t)Sign::Inn + i] = read(kMore[i]);
    // The heads with a white rim that the game has for its four: Mario, Luigi, Peach, Bowser. Each kind of disc has another number of pictures.
    std::vector<uint8_t> file;
    constexpr uint32_t kQuestion = 19;
    for (const char* language : {"us", "jp"})
        if (Picture one; disc.file(std::string("win/") + language + "/pause.tpl", file) && picture(Bytes(file), kQuestion, larger, 4, one)) {
            all[(size_t)Sign::Hint] = trimmed(one);
            break;
        }
    if (!disc.file("wicon.tpl", file)) return all;
    const Bytes icons(file);
    const uint32_t count = pictures(icons), first = count == 435 ? 408 : count == 470 ? 445 : count == 479 ? 454 : 0;
    constexpr Sign kHeads[] = {Sign::Mario, Sign::Luigi, Sign::Peach, Sign::Bowser};
    for (uint32_t i = 0; i < 4 && first; i++)
        if (Picture one; picture(icons, first + i, larger, 4, one)) all[(size_t)kHeads[i]] = trimmed(one);
    return all;
}

}  // namespace art
