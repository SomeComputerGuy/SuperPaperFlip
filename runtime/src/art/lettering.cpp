// SPDX-License-Identifier: MPL-2.0
#include "lettering.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace art {
namespace {

constexpr int kUnits = 64, kFiner = 3, kRim = 2;  // of the font for one of the picture's points; steps of an outline in one; empty points around
constexpr int kEm = 21 * kUnits;                  // so its letters are about as large as those of other fonts
constexpr float kInk = 0.45f;                     // where a letter's edge is
constexpr int kVersion = 1;                       // of the way from the pictures to the font file
constexpr uint32_t kMostCell = 64, kMostLetters = 1024, kNone = 0xFFFF;

struct Letter {
    std::vector<std::vector<std::pair<int, int>>> lines;  // closed ones, y upwards from the base line
    int wide = 0;
    void add(const Letter& other, int x, int y) {
        for (auto line : other.lines) {
            for (auto& [px, py] : line) px += x, py += y;
            lines.push_back(std::move(line));
        }
    }
};

struct Field {  // how much ink there is, at every point of a grid that is finer than the picture
    int w, h;
    std::vector<float> ink;
    float at(int x, int y) const { return ink[(size_t)y * w + x]; }
};

std::array<float, 4> weights(float t) {
    return {((-0.5f * t + 1) * t - 0.5f) * t, (1.5f * t - 2.5f) * t * t + 1, ((-1.5f * t + 2) * t + 0.5f) * t, (0.5f * t - 0.5f) * t * t};
}

Field finer(const std::vector<float>& cell, int cw, int ch) {
    Field f{(cw + 2 * kRim) * kFiner + 1, (ch + 2 * kRim) * kFiner + 1, {}};
    f.ink.resize((size_t)f.w * f.h);
    for (int y = 1; y < f.h - 1; y++)
        for (int x = 1; x < f.w - 1; x++) {
            const float sx = (float)x / kFiner - kRim - 0.5f, sy = (float)y / kFiner - kRim - 0.5f;
            const int x0 = (int)std::floor(sx), y0 = (int)std::floor(sy);
            const auto wx = weights(sx - (float)x0), wy = weights(sy - (float)y0);
            float v = 0;
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) {
                    const int px = x0 - 1 + i, py = y0 - 1 + j;
                    if (px >= 0 && px < cw && py >= 0 && py < ch) v += wx[(size_t)i] * wy[(size_t)j] * cell[(size_t)py * cw + px];
                }
            f.ink[(size_t)y * f.w + x] = v;
        }
    return f;  // its rim stays empty, so every outline is closed
}

// The outlines, with the ink always on the same side. `base`: the base line, in points from the top.
Letter trace(const Field& f, int left, int base) {
    // an edge of the grid, by the point it begins at: x * 2 for the one to the right, + 1 for the one downwards
    const auto edge = [&](int x, int y, bool down) { return (y * f.w + x) * 2 + down; };
    std::map<int, int> next;
    for (int y = 0; y + 1 < f.h; y++)
        for (int x = 0; x + 1 < f.w; x++) {
            const float corner[4] = {f.at(x, y), f.at(x + 1, y), f.at(x + 1, y + 1), f.at(x, y + 1)};
            const int side[4] = {edge(x, y, false), edge(x + 1, y, true), edge(x, y + 1, false), edge(x, y, true)};
            const bool middle = corner[0] + corner[1] + corner[2] + corner[3] >= 4 * kInk;
            // from each side where the ink begins to the one where it ends, clockwise
            int begins[2], ends[2], n = 0, m = 0;
            for (int i = 0; i < 4; i++) {
                const bool here = corner[i] >= kInk, then = corner[(i + 1) % 4] >= kInk;
                if (!here && then) begins[n++] = i;
                if (here && !then) ends[m++] = i;
            }
            for (int i = 0; i < n; i++) {
                int to = ends[0];
                if (n == 2) {
                    const int after = (begins[i] + 1) % 4, before = (begins[i] + 3) % 4;  // two corners across: joined if there is ink between them
                    to = middle ? before : after;
                }
                next[side[begins[i]]] = side[to];
            }
        }
    const auto point = [&](int e) {
        const int x = e / 2 % f.w, y = e / 2 / f.w;
        const bool down = e & 1;
        const float a = f.at(x, y), b = down ? f.at(x, y + 1) : f.at(x + 1, y), t = (kInk - a) / (b - a);
        return std::pair{((float)x + (down ? 0 : t)) / kFiner - kRim, ((float)y + (down ? t : 0)) / kFiner - kRim};
    };
    Letter l;
    while (!next.empty()) {
        std::vector<std::pair<int, int>> line;
        for (auto it = next.begin(); it != next.end();) {
            const auto [x, y] = point(it->first);
            const std::pair<int, int> p{(int)std::lround((x - (float)left) * kUnits), (int)std::lround(((float)base - y) * kUnits)};
            if (line.empty() || p != line.back()) line.push_back(p);
            const int to = it->second;
            next.erase(it);
            it = next.find(to);
        }
        if (line.size() > 1 && line.back() == line.front()) line.pop_back();
        if (line.size() > 2) l.lines.push_back(std::move(line));
    }
    return l;
}

void u16(std::string& s, int v) { s += (char)(v >> 8), s += (char)v; }
void u32(std::string& s, uint32_t v) { u16(s, (int)(v >> 16)), u16(s, (int)(v & 0xFFFF)); }

std::string outline(const Letter& l) {
    std::string s;
    size_t points = 0;
    for (const auto& line : l.lines) points += line.size();
    if (!points || points > 0x7FFF) return s;
    int x0 = 0x7FFF, y0 = 0x7FFF, x1 = -0x7FFF, y1 = -0x7FFF;
    for (const auto& line : l.lines)
        for (const auto& [x, y] : line) x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    for (const int v : {(int)l.lines.size(), x0, y0, x1, y1}) u16(s, v);
    int last = -1;
    for (const auto& line : l.lines) u16(s, last += (int)line.size());
    u16(s, 0);  // no instructions
    s.append(points, 1);
    int before = 0;
    for (const auto& line : l.lines)
        for (const auto& p : line) u16(s, p.first - std::exchange(before, p.first));
    before = 0;
    for (const auto& line : l.lines)
        for (const auto& p : line) u16(s, p.second - std::exchange(before, p.second));
    s.resize((s.size() + 3) / 4 * 4);
    return s;
}

std::string wide(const std::string& s) {
    std::string all;
    for (const char c : s) u16(all, c);
    return all;
}

std::string font_file(const std::map<uint32_t, Letter>& letters, int up, int down, const std::string& unique) {
    constexpr int kFirst = 0x20;
    const int count = (int)letters.size() + 1;
    std::string glyf, loca, hmtx, cmap, head, hhea, maxp, name, post, os2;
    int widest = 0, points = 0, lines = 0, number = 1;
    u32(loca, 0), u32(loca, 0);  // the first one is for what is missing: empty
    u16(hmtx, kEm / 2), u16(hmtx, 0);
    for (const int v : {0, 1, 3, 10, 0, 12, 12, 0}) u16(cmap, v);
    u32(cmap, 16 + 12 * (uint32_t)letters.size()), u32(cmap, 0), u32(cmap, (uint32_t)letters.size());
    for (const auto& [code, l] : letters) {
        const std::string one = outline(l);
        int left = 0, all = 0;
        if (!one.empty()) left = (int16_t)((uint8_t)one[2] << 8 | (uint8_t)one[3]);
        for (const auto& line : l.lines) all += (int)line.size();
        glyf += one;
        u32(loca, (uint32_t)glyf.size());
        u16(hmtx, l.wide), u16(hmtx, left);
        u32(cmap, code), u32(cmap, code), u32(cmap, (uint32_t)number++);
        widest = std::max(widest, l.wide), points = std::max(points, all), lines = std::max(lines, (int)l.lines.size());
    }
    u32(head, 0x10000), u32(head, 0x10000), u32(head, 0), u32(head, 0x5F0F3CF5), u16(head, 0), u16(head, kEm);
    for (int i = 0; i < 4; i++) u32(head, 0);  // no dates
    for (const int v : {-kEm, -down, 2 * kEm, up, 0, 8, 2, 1, 0}) u16(head, v);
    u32(hhea, 0x10000);
    for (const int v : {up, -down, 0, widest, 0, 0, widest, 1, 0, 0, 0, 0, 0, 0, 0, count}) u16(hhea, v);
    u32(maxp, 0x10000);
    for (const int v : {count, points, lines, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0}) u16(maxp, v);
    const std::string called = wide("Lettering");
    for (const int v : {0, 5, 6 + 5 * 12}) u16(name, v);
    for (const int id : {1, 2, 3, 4, 6})
        for (const int v : {3, 1, 0x409, id, (int)(id == 3 ? unique : called).size(), id == 3 ? (int)called.size() : 0}) u16(name, v);
    name += called + unique;
    u32(post, 0x30000);
    for (int i = 0; i < 7; i++) u32(post, 0);
    for (const int v : {0, kEm / 2, 400, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}) u16(os2, v);
    os2.append(10 + 16 + 4, 0);
    for (const int v : {0x40, kFirst, 0xFFFF, up, -down, 0, up, down}) u16(os2, v);

    const std::pair<const char*, std::string*> tables[] = {{"OS/2", &os2}, {"cmap", &cmap}, {"glyf", &glyf}, {"head", &head}, {"hhea", &hhea}, {"hmtx", &hmtx}, {"loca", &loca}, {"maxp", &maxp}, {"name", &name}, {"post", &post}};
    std::string file, all;
    const int n = (int)std::size(tables);
    u32(file, 0x10000);
    for (const int v : {n, 128, 3, n * 16 - 128}) u16(file, v);
    for (const auto& [tag, table] : tables) {
        const size_t size = table->size(), at = 12 + 16 * (size_t)n + all.size();
        table->resize((size + 3) / 4 * 4);
        uint32_t sum = 0;
        for (size_t i = 0; i < table->size(); i++) sum += (uint32_t)(uint8_t)(*table)[i] << (24 - 8 * (i % 4));
        file += tag;
        u32(file, sum), u32(file, (uint32_t)at), u32(file, (uint32_t)size);
        all += *table;
    }
    return file + all;
}

}  // namespace

std::string lettering(const Bytes& file, const std::string& kept) {
    if (file.u32(0) != 0x464F4E54 || file.u32(4) != 0x62666E31) return "";  // FONT bfn1
    const std::string unique = wide("SuperPaperFlip " + std::to_string(kVersion) + " " + std::to_string(key_of(file.range(0, file.size()), file.size())));
    if (kept.find(unique) != std::string::npos) return kept;
    int up = 0, down = 0;
    std::map<uint32_t, std::pair<int, int>> spaces;  // of each picture: what is empty at its left, and how wide it is
    std::map<uint32_t, uint32_t> codes;              // characters and their pictures
    uint64_t pictures = 0;
    for (uint64_t at = 32; file.has(at, 8) && !file.bad();) {
        const uint32_t kind = file.u32(at), size = file.u32(at + 4);
        if (size < 8) break;
        const uint32_t from = file.u16(at + 8), to = file.u16(at + 10);
        if (kind == 0x494E4631) {  // INF1
            if (from != 0) return "";  // its characters are not Latin-1
            up = file.u16(at + 10), down = file.u16(at + 12);
        } else if (kind == 0x57494431) {  // WID1
            for (uint32_t i = from; i <= to && i < kMostLetters; i++) spaces[i] = {(int8_t)file.u8(at + 12 + 2 * (i - from)), file.u8(at + 13 + 2 * (i - from))};
        } else if (kind == 0x4D415031) {  // MAP1
            const uint32_t first = file.u16(at + 10), last = file.u16(at + 12), n = file.u16(at + 14);
            if (from == 0) for (uint32_t c = first; c <= last && c < 256; c++) codes[c] = c - first;
            if (from == 2) for (uint32_t i = 0; i < n && i < 256; i++) codes[first + i] = file.u16(at + 16 + 2 * i);
            if (from == 3) for (uint32_t i = 0; i < n && i < 256; i++) codes[file.u16(at + 16 + 4 * i)] = file.u16(at + 18 + 4 * i);
        } else if (kind == 0x474C5931) {  // GLY1
            pictures = at;
        }
        at += size;
    }
    const uint32_t first = file.u16(pictures + 8), last = file.u16(pictures + 10), cw = file.u16(pictures + 12), ch = file.u16(pictures + 14), sheet = file.u32(pictures + 16);
    const uint32_t format = file.u16(pictures + 20), columns = file.u16(pictures + 22), rows = file.u16(pictures + 24), tw = file.u16(pictures + 26), th = file.u16(pictures + 28);
    if (file.bad() || !pictures || format != 0 || !cw || !ch || cw > kMostCell || ch > kMostCell || !columns || !rows || columns * cw > tw || rows * ch > th || tw % 8 || th % 8 || (uint64_t)tw * th / 2 > sheet ||
        up <= 0 || up > (int)kMostCell || down < 0 || down > (int)kMostCell)
        return "";

    std::map<uint32_t, Letter> letters;
    std::vector<float> cell((size_t)cw * ch);
    for (const auto& [code, picture] : codes) {
        if (code < 0x20 || code > 0xFF || picture == kNone || picture < first || picture > last) continue;
        const uint32_t i = picture - first, place = i % (columns * rows), x0 = place % columns * cw, y0 = place / columns * ch;
        const uint64_t from = pictures + 32 + (uint64_t)(i / (columns * rows)) * sheet;
        for (uint32_t y = 0; y < ch; y++)
            for (uint32_t x = 0; x < cw; x++) {  // 4 bits for each point, in blocks of 8 x 8
                const uint32_t px = x0 + x, py = y0 + y;
                const uint8_t two = file.u8(from + (py / 8 * (tw / 8) + px / 8) * 32 + py % 8 * 4 + px % 8 / 2);
                cell[(size_t)y * cw + x] = (float)(px % 2 ? two & 15 : two >> 4) / 15;
            }
        const auto [left, wide] = spaces.contains(picture) ? spaces[picture] : std::pair{0, (int)cw};
        Letter& l = letters[code] = trace(finer(cell, (int)cw, (int)ch), left, up);
        l.wide = wide * kUnits;
    }
    if (file.bad() || !letters.contains('H') || letters['H'].lines.empty()) return "";
    letters.erase(' ');
    letters[' '].wide = letters.contains('n') ? letters['n'].wide * 2 / 3 : kEm / 3;
    letters[0xA0] = letters[' '], letters[0x202F].wide = letters[' '].wide / 2;  // the ones that keep words together

    // what our texts need besides, put together from its own letters
    const auto top = [](const Letter& l) { int y = -0x7FFF; for (const auto& line : l.lines) for (const auto& p : line) y = std::max(y, p.second); return y; };
    const auto low = [](const Letter& l) { int y = 0x7FFF; for (const auto& line : l.lines) for (const auto& p : line) y = std::min(y, p.second); return y; };
    const auto more = [&](uint32_t code, uint32_t of, int times, int raised) {
        if (letters.contains(code) || !letters.contains(of)) return;
        Letter l;
        for (int i = 0; i < times; i++) {
            l.add(letters[of], l.wide, raised);
            l.wide += letters[of].wide;
        }
        letters[code] = std::move(l);
    };
    const int tall = top(letters['H']);
    more(0xB7, '.', 1, tall / 3);
    more(0x2026, '.', 3, 0);
    if (letters.contains(',')) {
        const int raised = tall - top(letters[',']);
        more(0x2019, ',', 1, raised), more(0x201D, ',', 2, raised);
        more(0x201A, ',', 1, 0), more(0x201E, ',', 2, 0);
    }
    more(0x2018, '\'', 1, 0), more(0x201C, '"', 1, 0);
    more(0x2013, '-', 1, 0), more(0x2014, '-', 2, 0);
    if (letters.contains('~') && !letters['~'].lines.empty())
        for (const auto& [code, of] : {std::pair{0xE3u, 'a'}, {0xF5u, 'o'}, {0xC3u, 'A'}, {0xD5u, 'O'}}) {
            if (letters.contains(code) || !letters.contains((uint32_t)of)) continue;
            const Letter sign = letters['~'];
            Letter l = letters[(uint32_t)of];
            l.add(sign, (l.wide - sign.wide) / 2, top(l) + kUnits - low(sign));
            letters[code] = std::move(l);
        }
    return font_file(letters, up * kUnits, down * kUnits, unique);
}

}  // namespace art
