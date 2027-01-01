// SPDX-License-Identifier: MIT
#include "figure.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <utility>

namespace art {
namespace {

constexpr float kStep = 1 / 16.0f, kDegrees = 3.14159265f / 180, kFar = 1e5f;
constexpr uint32_t kMostShapes = 4096, kMostGroups = 8192, kMostMotions = 1024, kMostKeys = 4096, kMostCorners = 1 << 18, kMostSteps = 1 << 20;
constexpr int kDeep = 100, kNone = -1, kPlain = -2;
constexpr float kLongest = 600;                             // frames of a motion that are looked through for its box
constexpr int kMostCompared = 1 << 16, kMostCells = 64;     // pieces against a plane in one pose; repeats of a texture on a piece: only a damaged file needs more
constexpr float kFlat = 2e-3f;                              // game units: what is no further apart lies in one plane, and the later one covers
constexpr int kSheet = 512, kRim = 2;               // pixels

using Matrix = std::array<float, 12>;  // three rows of four
constexpr Matrix kSame = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

Matrix times(const Matrix& a, const Matrix& b) {
    Matrix m;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + (c == 3 ? a[r * 4 + 3] : 0);
    return m;
}

Matrix moved(float x, float y, float z) { return {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z}; }
Matrix sized(float x, float y, float z) { return {x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0}; }

Matrix turned(int axis, float degrees) {
    const float s = std::sin(degrees * kDegrees), c = std::cos(degrees * kDegrees);
    const int i = (axis + 1) % 3, k = (axis + 2) % 3;
    Matrix m = kSame;
    m[i * 4 + i] = m[k * 4 + k] = c;
    m[i * 4 + k] = -s;
    m[k * 4 + i] = s;
    return m;
}

// where the pixel `i` beside a texture of `n` comes from
int cell(int i, int n, bool mirror, bool repeat) {
    if (mirror) {
        i = (i % (2 * n) + 2 * n) % (2 * n);
        return i < n ? i : 2 * n - 1 - i;
    }
    return repeat ? (i % n + n) % n : std::clamp(i, 0, n - 1);
}

struct Piece {
    struct At {
        float x, y, z, s, t;
        std::array<float, 4> c;
    };
    std::vector<At> at;       // around it
    std::array<float, 4> on;  // its plane: x, y, z times the first three, plus the last, is the distance from it; towards us is more
    const void* cell;
    uint32_t wrap;
};

Piece::At between(const Piece::At& a, const Piece::At& b, float part) {
    Piece::At m;
    m.x = std::lerp(a.x, b.x, part), m.y = std::lerp(a.y, b.y, part), m.z = std::lerp(a.z, b.z, part), m.s = std::lerp(a.s, b.s, part), m.t = std::lerp(a.t, b.t, part);
    for (size_t i = 0; i < 4; i++) m.c[i] = std::lerp(a.c[i], b.c[i], part);
    return m;
}

// the part of `from` where `away` is above 0, and the rest
template <typename Away>
std::pair<Piece, Piece> cut(const Piece& from, const Away& away) {
    std::pair<Piece, Piece> to{{{}, from.on, from.cell, from.wrap}, {{}, from.on, from.cell, from.wrap}};
    for (size_t i = 0; i < from.at.size(); i++) {
        const Piece::At &a = from.at[i], &b = from.at[(i + 1) % from.at.size()];
        const float d = away(a), e = away(b);
        if (d >= 0) to.first.at.push_back(a);
        if (d <= 0) to.second.at.push_back(a);
        if ((d > 0 && e < 0) || (d < 0 && e > 0)) {
            to.first.at.push_back(between(a, b, d / (d - e)));
            to.second.at.push_back(to.first.at.back());
        }
    }
    return to;
}

// Puts them in the order in which they cover each other. One that goes through another one is cut there.
void sort(std::vector<Piece> all, std::vector<Piece>& out, int& left) {
    while (!all.empty()) {
        if ((left -= (int)all.size()) < 0) return;
        const std::array<float, 4> on = all[all.size() / 2].on;
        const size_t middle = all.size() / 2;
        const auto away = [&](const Piece::At& p) { return on[0] * p.x + on[1] * p.y + on[2] * p.z + on[3]; };
        std::vector<Piece> behind, same, before;
        for (size_t i = 0; i < all.size(); i++) {
            float low = 0, high = 0;
            for (const Piece::At& p : all[i].at) low = std::min(low, away(p)), high = std::max(high, away(p));
            if (i == middle || (low >= -kFlat && high <= kFlat)) same.push_back(std::move(all[i]));
            else if (low >= -kFlat) before.push_back(std::move(all[i]));
            else if (high <= kFlat) behind.push_back(std::move(all[i]));
            else {
                auto [one, other] = cut(all[i], away);
                before.push_back(std::move(one));
                behind.push_back(std::move(other));
            }
        }
        sort(std::move(behind), out, left);
        std::move(same.begin(), same.end(), std::back_inserter(out));
        all = std::move(before);
    }
}

}  // namespace

void Box::add(const Box& o) {
    if (o.empty()) return;
    if (empty()) *this = o;
    left = std::min(left, o.left);
    bottom = std::min(bottom, o.bottom);
    right = std::max(right, o.right);
    top = std::max(top, o.top);
}

std::string Figure::texture_file(const Bytes& b) { return b.name(0x44, 0x40); }

int Figure::motion(const std::string& name) const {
    for (size_t i = 0; i < motions_.size(); i++)
        if (motions_[i].name == name) return (int)i;
    return -1;
}

void Figure::hide(const std::string& name) {
    for (Group& g : groups_) g.hidden |= g.name == name;
}

std::unique_ptr<Figure> Figure::read(const Bytes& b) {
    std::unique_ptr<Figure> f(new Figure);
    const uint32_t points = b.u32(0xF0), colours = b.u32(0x100), places = b.u32(0x128), turns = b.u32(0x12C), bases = b.u32(0x130), names = b.u32(0x134),
                   seen = b.u32(0x13C), nodes = b.u32(0x140), groups = b.u32(0x144);
    const uint64_t points_at = b.u32(0x154), colours_at = b.u32(0x164), places_at = b.u32(0x18C), turns_at = b.u32(0x190), bases_at = b.u32(0x194), names_at = b.u32(0x198),
                   seen_at = b.u32(0x1A0), nodes_at = b.u32(0x1A4), groups_at = b.u32(0x1A8);
    if (b.bad() || !groups || groups > kMostGroups || bases != turns || !b.has(points_at, points, 12) || !b.has(colours_at, colours, 4) || !b.has(places_at, places, 8) ||
        !b.has(turns_at, turns, 0x18) || !b.has(bases_at, bases, 8) || !b.has(names_at, names, 0x40) || !b.has(seen_at, seen) || !b.has(nodes_at, nodes, 4) ||
        !b.has(groups_at, groups, 0x58)) return nullptr;
    for (uint32_t i = 0; i < points; i++) f->still_.points.push_back({b.f32(points_at + i * 12), b.f32(points_at + i * 12 + 4), b.f32(points_at + i * 12 + 8)});
    for (uint32_t i = 0; i < colours; i++) {
        const uint8_t* const c = b.range(colours_at + i * 4, 4);
        f->colours_.push_back(c[0] | c[1] << 8 | c[2] << 16 | (uint32_t)c[3] << 24);
    }
    for (uint32_t i = 0; i < places; i++) f->places_.push_back({b.f32(places_at + i * 8), b.f32(places_at + i * 8 + 4)});
    for (uint32_t i = 0; i < turns; i++) {
        const uint64_t at = turns_at + i * 0x18;
        f->still_.turns.push_back({b.u8(at), b.f32(at + 4), b.f32(at + 8), b.f32(at + 12), b.f32(at + 16), b.f32(at + 20)});
        f->bases_.push_back({b.u32(bases_at + i * 8), b.u32(bases_at + i * 8 + 4)});
    }
    for (uint32_t i = 0; i < names; i++) f->names_.push_back(b.u32(names_at + i * 0x40 + 4));
    for (uint32_t i = 0; i < seen; i++) f->still_.seen.push_back(b.u8(seen_at + i));
    for (uint32_t i = 0; i < nodes; i++) f->still_.nodes.push_back(b.f32(nodes_at + i * 4));
    for (uint32_t i = 0; i < groups; i++) {
        const uint64_t at = groups_at + i * 0x58;
        f->groups_.push_back({(int)b.u32(at + 0x40), (int)b.u32(at + 0x44), (int)b.u32(at + 0x48), b.u32(at + 0x4C), b.u32(at + 0x50), b.u32(at + 0x54) != 0, false, b.name(at, 0x40)});
    }
    return f->read_shapes(b) && f->read_motions(b) && !b.bad() ? std::move(f) : nullptr;
}

bool Figure::read_shapes(const Bytes& b) {
    const uint32_t shapes = b.u32(0xE8), fans = b.u32(0xEC), parts = b.u32(0x138), point_list = b.u32(0xF4), colour_list = b.u32(0x104), place_list = b.u32(0x108);
    const uint64_t shapes_at = b.u32(0x14C), fans_at = b.u32(0x150), points_at = b.u32(0x158), colours_at = b.u32(0x168), places_at = b.u32(0x16C), parts_at = b.u32(0x19C);
    if (shapes > kMostShapes || !b.has(shapes_at, shapes, 0xA8) || !b.has(fans_at, fans, 8) || !b.has(parts_at, parts, 0x6C) || !b.has(points_at, point_list, 4) ||
        !b.has(colours_at, colour_list, 4) || !b.has(places_at, place_list, 4)) return false;
    uint64_t corners = 0;
    for (uint32_t i = 0; i < shapes; i++) {
        const uint64_t at = shapes_at + i * 0xA8ull;
        const uint32_t point = b.u32(at + 0x40), colour = b.u32(at + 0x50), place = b.u32(at + 0x58), first = b.u32(at + 0x98), count = b.u32(at + 0x9C);
        if (first > parts || count > parts - first) return false;
        Shape shape;
        shape.look = b.u32(at + 0xA0);
        shape.hidden = b.u32(at + 0xA4);
        for (uint32_t k = first; k < first + count; k++) {
            const uint64_t from = parts_at + k * 0x6Cull;
            const uint32_t textured = b.u32(from), fan = b.u32(from + 0x38), all = b.u32(from + 0x3C), points = b.u32(from + 0x40), colours = b.u32(from + 0x48), places = b.u32(from + 0x4C);
            if (fan > fans || all > fans - fan) return false;
            Part part;
            if (textured) {
                part.texture = (int)b.u32(from + 0x10);
                if (part.texture < 0 || (size_t)part.texture >= bases_.size()) return false;
            }
            for (uint32_t j = fan; j < fan + all; j++) {
                const uint64_t start = b.u32(fans_at + j * 8ull);
                const uint32_t n = b.u32(fans_at + j * 8ull + 4);
                if (n > kMostCorners || (corners += n) > kMostCorners) return false;
                part.fans.push_back(n);
                for (uint32_t c = 0; c < n; c++) {
                    if (start + c + points >= point_list || start + c + colours >= colour_list || (textured && start + c + places >= place_list)) return false;
                    const uint64_t p = (uint64_t)point + b.u32(points_at + (start + c + points) * 4), q = (uint64_t)colour + b.u32(colours_at + (start + c + colours) * 4),
                                   r = textured ? (uint64_t)place + b.u32(places_at + (start + c + places) * 4) : 0;
                    if (p >= still_.points.size() || q >= colours_.size() || (textured && r >= places_.size())) return false;
                    part.corners.push_back({(uint32_t)p, (uint32_t)q, (uint32_t)r});
                }
            }
            shape.parts.push_back(std::move(part));
        }
        shapes_.push_back(std::move(shape));
    }
    return true;
}

bool Figure::read_motions(const Bytes& b) {
    const uint32_t count = b.u32(0x148);
    const uint64_t table = b.u32(0x1AC);
    if (count > kMostMotions || !b.has(table, count, 0x40)) return false;
    uint64_t steps = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint64_t at = b.u32(table + i * 0x40 + 0x3C);
        if (!at) continue;
        const uint64_t loop = at + b.u32(at + 0x24), keys = at + b.u32(at + 0x28), points = at + b.u32(at + 0x2C), turns = at + b.u32(at + 0x34), seen = at + b.u32(at + 0x38),
                       nodes = at + b.u32(at + 0x3C);
        const uint32_t key_count = b.u32(at + 8);
        if (!key_count || key_count > kMostKeys || !b.has(keys, key_count, 0x2C)) return false;
        Motion m{b.name(table + i * 0x40, 0x3C), b.f32(loop + 4), b.f32(loop + 8), b.u32(loop) != 0};
        if (!(m.from >= 0 && m.to >= m.from && m.to <= 36000)) return false;
        std::vector<Key> all;
        for (uint32_t k = 0; k < key_count; k++) {
            const uint64_t from = keys + k * 0x2Cull;
            // where the steps of one kind for this key are, and how many
            const auto some = [&](uint64_t start, uint32_t word, uint32_t each, uint32_t& n) {
                n = b.u32(from + word + 4);
                if ((steps += n) > kMostSteps) n = 0, steps = kMostSteps + 1ull;
                return start + (uint64_t)b.u32(from + word) * each;
            };
            Key key;
            key.time = b.f32(from);
            if (!std::isfinite(key.time)) return false;
            uint32_t n;
            uint64_t p = some(points, 0x04, 4, n);
            if (const uint8_t* s = b.range(p, n, 4))
                for (; n; n--, s += 4) key.points.push_back({s[0], (int8_t)s[1], (int8_t)s[2], (int8_t)s[3]});
            p = some(turns, 0x14, 12, n);
            if (!b.has(p, n, 12)) return false;
            for (; n; n--, p += 12) key.turns.push_back({b.u8(p), (int8_t)b.u8(p + 1), b.f32(p + 4), b.f32(p + 8)});
            p = some(seen, 0x1C, 2, n);
            if (const uint8_t* s = b.range(p, n, 2))
                for (; n; n--, s += 2) key.seen.push_back({s[0], (int8_t)s[1]});
            p = some(nodes, 0x24, 4, n);
            if (const uint8_t* s = b.range(p, n, 4))
                for (; n; n--, s += 4) key.nodes.push_back({s[0], (int8_t)s[1], (int8_t)s[2], (int8_t)s[3]});
            if (b.bad() || steps > kMostSteps) return false;
            all.push_back(std::move(key));
        }
        motions_.push_back(std::move(m));
        keys_.push_back(std::move(all));
    }
    return true;
}

// `part` of the way to `key`, which takes `length` frames
bool Figure::apply(const Key& key, float part, float length) {
    size_t at = 0;
    for (const PointStep& s : key.points) {
        if ((at += s.skip) >= now_.points.size()) return false;
        Point& p = now_.points[at];
        p.x += (float)s.x * kStep * part, p.y += (float)s.y * kStep * part, p.z += (float)s.z * kStep * part;
    }
    if (part >= 1) {
        at = 0;
        for (const TurnStep& s : key.turns) {
            if ((at += s.skip) >= now_.turns.size()) return false;
            Turn& t = now_.turns[at];
            t.add = (uint8_t)(t.add + s.add), t.move_s += s.s, t.move_t += s.t;
        }
        at = 0;
        for (const SeenStep& s : key.seen) {
            if ((at += s.skip) >= now_.seen.size()) return false;
            if (s.to) now_.seen[at] = s.to == 1;
        }
    }
    at = 0;
    for (const NodeStep& s : key.nodes) {
        if ((at += s.skip) >= now_.nodes.size()) return false;
        const float by = (float)s.by * kStep;
        if (part >= 1) {
            now_.nodes[at] += by;
            continue;
        }
        if (std::abs(s.out) >= 89) continue;  // it stays as it is until the key
        const float t = part, t2 = t * t, t3 = t2 * t;
        now_.nodes[at] += (t3 - t2) * length * std::tan((float)s.out * kDegrees) + (3 * t2 - 2 * t3) * by + (t3 - 2 * t2 + t) * length * std::tan((float)s.in * kDegrees);
    }
    return true;
}

Matrix Figure::node(uint32_t at, int parent) const {
    const float* const v = &now_.nodes[at];
    Matrix scale = times(times(moved(v[15] + v[21], v[16] + v[22], v[17] + v[23]), sized(v[3], v[4], v[5])), moved(-v[15], -v[16], -v[17]));
    Matrix turn = kSame;
    for (int axis = 2; axis >= 0; axis--) turn = times(turn, turned(axis, v[9 + axis]));
    for (int axis = 2; axis >= 0; axis--) turn = times(turn, turned(axis, v[6 + axis] * 2));
    turn = times(times(moved(v[12] + v[18], v[13] + v[19], v[14] + v[20]), turn), moved(-v[12], -v[13], -v[14]));
    if (parent >= 0) {
        const float* const p = &now_.nodes[(size_t)parent];
        turn = times(sized(1 / p[3], 1 / p[4], 1 / p[5]), turn);
    }
    return times(times(moved(v[0], v[1], v[2]), turn), scale);
}

bool Figure::place(int group, int parent, const Matrix& at, int deep, size_t& visits) {
    for (; group != -1; group = groups_[(size_t)group].next) {
        if (group < 0 || (size_t)group >= groups_.size() || deep > kDeep || ++visits > groups_.size()) return false;
        const Group& g = groups_[(size_t)group];
        if (g.seen >= now_.seen.size() || now_.nodes.size() < 24 || g.node > now_.nodes.size() - 24) return false;
        if (!now_.seen[g.seen] || g.hidden) continue;
        const Matrix here = times(at, node(g.node, g.own_scale && parent >= 0 ? (int)groups_[(size_t)parent].node : -1));
        if (g.shape != -1) {
            if (g.shape < 0 || (size_t)g.shape >= shapes_.size()) return false;
            placed_.push_back({here, g.shape});
        }
        if (g.child != -1 && !place(g.child, group, here, deep + 1, visits)) return false;
    }
    return true;
}

bool Figure::pose(int motion, float time) {
    now_ = still_;
    placed_.clear();
    if (motion >= 0) {
        const std::vector<Key>& keys = keys_[(size_t)motion];
        size_t next = 0;
        while (next < keys.size() && (keys.size() == 1 || time >= keys[next].time))
            if (!apply(keys[next++], 1, 0)) return false;
        if (next > 0 && next < keys.size()) {
            const float length = keys[next].time - keys[next - 1].time;
            if (length > 0 && !apply(keys[next], (time - keys[next - 1].time) / length, length)) return false;
        }
    }
    size_t visits = 0;
    if (!place((int)groups_.size() - 1, -1, kSame, 0, visits)) return false;
    for (const Placed& p : placed_)
        for (float v : p.at)
            if (!(std::fabs(v) < kFar)) return false;
    return true;
}

Box Figure::seen() const {
    Box box;
    bool first = true;
    for (const Placed& p : placed_)
        for (const Part& part : shapes_[(size_t)p.shape].parts)
            for (const Edge& c : part.corners) {
                const Point& q = now_.points[c.point];
                const float x = p.at[0] * q.x + p.at[1] * q.y + p.at[2] * q.z + p.at[3], y = p.at[4] * q.x + p.at[5] * q.y + p.at[6] * q.z + p.at[7];
                if (!(std::fabs(x) < kFar && std::fabs(y) < kFar)) continue;
                if (first) box = {x, y, x, y};
                first = false;
                box = {std::min(box.left, x), std::min(box.bottom, y), std::max(box.right, x), std::max(box.top, y)};
            }
    return box;
}

int Figure::texture(const Part& part) const {
    if (part.texture < 0) return kPlain;
    const uint64_t name = (uint64_t)bases_[(size_t)part.texture].first + now_.turns[(size_t)part.texture].add;
    return name < names_.size() ? (int)names_[name] : kNone;
}

bool Figure::prepare(const Bytes& textures, const std::vector<int>& motions, size_t measured, Box& box, Picture& sheet, const Larger& larger, int most) {
    struct Loaded {
        Picture picture;
        uint32_t wrap;
    };
    std::map<Seen, Loaded> all;
    for (size_t i = 0; i < motions.size(); i++) {
        const int m = motions[i];
        const Motion& motion = motions_[(size_t)m];
        for (float t = motion.from; t <= std::min(motion.to, motion.from + kLongest); t++) {
            if (!pose(m, t)) return false;
            if (i < measured) box.add(seen());
            for (const Placed& p : placed_)
                for (const Part& part : shapes_[(size_t)p.shape].parts) {
                    const int name = texture(part);
                    if (name == kNone) continue;
                    const auto [to, added] = all.try_emplace({(uint32_t)name, shapes_[(size_t)p.shape].look == 3});
                    if (!added) continue;
                    if (name == kPlain) {
                        to->second = {{1, 1, {0xFFFFFFFF}}, 0};
                        continue;
                    }
                    to->second.wrap = bases_[(size_t)part.texture].wrap;
                    if (!picture(textures, (uint32_t)name, larger, most, to->second.picture)) return false;
                }
        }
    }
    if (box.empty() || all.empty()) return false;

    std::vector<std::pair<Seen, const Loaded*>> order;
    for (const auto& [seen, loaded] : all) order.emplace_back(seen, &loaded), sheet.w = std::max(sheet.w, loaded.picture.w + 2 * kRim);
    std::ranges::stable_sort(order, [](const auto& a, const auto& b) { return a.second->picture.h > b.second->picture.h; });
    sheet.w = std::max(sheet.w, kSheet * (larger ? most : 1));
    int x = 0, y = 0, tall = 0;
    for (const auto& [seen, loaded] : order) {
        const Picture& p = loaded->picture;
        if (x + p.w + 2 * kRim > sheet.w) x = 0, y += std::exchange(tall, 0);
        cells_[seen] = {x + kRim, y + kRim, p.w, p.h};
        x += p.w + 2 * kRim;
        tall = std::max(tall, p.h + 2 * kRim);
    }
    sheet.h = y + tall;
    if (sheet.h > kMostSheet) {
        if (!larger) return false;
        cells_.clear();
        box = {}, sheet = {};
        return prepare(textures, motions, measured, box, sheet);
    }
    sheet.pixels.assign((size_t)sheet.w * (size_t)sheet.h, 0);
    for (const auto& [seen, loaded] : order) {
        const Picture& p = loaded->picture;
        const Cell& to = cells_[seen];
        for (int v = -kRim; v < p.h + kRim; v++)
            for (int u = -kRim; u < p.w + kRim; u++) {
                uint32_t from = p.pixels[(size_t)cell(v, p.h, loaded->wrap & 8, loaded->wrap & 2) * p.w + cell(u, p.w, loaded->wrap & 4, loaded->wrap & 1)];
                // the game shows a point whole or not at all, from half on; a part of that softness is left for the edges
                if (!seen.second) from = (from & 0xFFFFFF) | (uint32_t)std::clamp(2 * (int)(from >> 24) - 128, 0, 255) << 24;
                sheet.pixels[(size_t)(to.y + v) * sheet.w + (to.x + u)] = from;
            }
    }
    return true;
}

void Figure::pieces(std::vector<Corner>& out) const {
    std::vector<Piece> all, sorted;
    for (uint32_t pass = 0; pass < 3; pass++)
        for (const Placed& p : placed_) {
            const Shape& shape = shapes_[(size_t)p.shape];
            if ((shape.look == 3 ? 2u : shape.look == 2 ? 1u : 0u) != pass) continue;
            for (const Part& part : shape.parts) {
                const int name = texture(part);
                const auto found = cells_.find({(uint32_t)name, shape.look == 3});
                if (name == kNone || found == cells_.end()) continue;
                const Turn turn = name == kPlain ? Turn{} : now_.turns[(size_t)part.texture];
                const uint32_t wrap = name == kPlain ? 0 : bases_[(size_t)part.texture].wrap;
                const float cs = std::cos(-turn.angle * kDegrees), sn = std::sin(-turn.angle * kDegrees);
                size_t at = 0;
                for (const uint32_t n : part.fans) {
                    std::vector<Piece::At> fan;
                    bool whole = true;
                    for (uint32_t k = 0; k < n; k++) {
                        const Edge& c = part.corners[at + k];
                        const Point& q = now_.points[c.point];
                        Piece::At v;
                        v.x = p.at[0] * q.x + p.at[1] * q.y + p.at[2] * q.z + p.at[3];
                        v.y = p.at[4] * q.x + p.at[5] * q.y + p.at[6] * q.z + p.at[7];
                        v.z = p.at[8] * q.x + p.at[9] * q.y + p.at[10] * q.z + p.at[11];
                        const std::array<float, 2> place = name == kPlain ? std::array{0.5f, 0.5f} : places_[c.place];
                        const float s = place[0] * turn.scale_s + turn.move_s - 0.5f, t = place[1] * turn.scale_t + turn.move_t - 0.5f;
                        v.s = cs * s - sn * t + 0.5f;
                        v.t = sn * s + cs * t + 0.5f;
                        for (size_t i = 0; i < 4; i++) v.c[i] = (float)(colours_[c.colour] >> (8 * i) & 0xFF);
                        whole &= std::fabs(v.x) < kFar && std::fabs(v.y) < kFar && std::fabs(v.z) < kFar && std::fabs(v.s) < 1e4f && std::fabs(v.t) < 1e4f;
                        fan.push_back(v);
                    }
                    at += n;
                    for (uint32_t k = 2; k < n && whole; k++) {
                        const Piece::At &a = fan[0], &b = fan[k - 1], &c = fan[k];
                        const float bx = b.x - a.x, by = b.y - a.y, bz = b.z - a.z, cx = c.x - a.x, cy = c.y - a.y, cz = c.z - a.z;
                        float nx = by * cz - bz * cy, ny = bz * cx - bx * cz, nz = bx * cy - by * cx;
                        if (std::fabs(nz) < 1e-6f || (shape.hidden == 0 && nz < 0) || (shape.hidden == 1 && nz > 0)) continue;
                        const float one = std::copysign(1 / std::hypot(nx, ny, nz), nz);
                        nx *= one, ny *= one, nz *= one;
                        all.push_back({{a, b, c}, {nx, ny, nz, -(nx * a.x + ny * a.y + nz * a.z)}, &found->second, wrap});
                    }
                }
            }
        }
    int left = kMostCompared;
    sort(std::move(all), sorted, left);

    // a texture that repeats is cut where it begins again
    for (Piece& from : sorted) {
        std::vector<Piece> parts;
        parts.push_back(std::move(from));
        for (float Piece::At::*const along : {&Piece::At::s, &Piece::At::t}) {
            constexpr float kOver = 1e-3f;
            for (size_t i = 0; i < parts.size() && parts.size() < kMostCells; i++) {
                float high = -1e9f;
                for (const Piece::At& p : parts[i].at) high = std::max(high, p.*along);
                const float low = std::ceil(high - kOver) - 1;
                bool over = false;
                for (const Piece::At& p : parts[i].at) over |= p.*along < low - kOver;
                if (!over) continue;
                auto [one, other] = cut(parts[i], [&](const Piece::At& p) { return p.*along - low; });
                parts[i] = std::move(one);
                parts.push_back(std::move(other));
            }
        }
        for (const Piece& p : parts) {
            const Cell& to = *(const Cell*)p.cell;
            float s = 1e9f, t = 1e9f;
            for (const Piece::At& a : p.at) s = std::min(s, a.s), t = std::min(t, a.t);
            const auto place = [](float v, float least, int size, bool mirror, bool repeat) {
                const float from = std::floor(least + 1e-3f);
                if (!mirror && !repeat) return std::clamp(v, 0.0f, 1.0f) * (float)size;
                v = std::clamp(v - from, 0.0f, 1.0f);
                return (mirror && (int)from & 1 ? 1 - v : v) * (float)size;
            };
            const auto corner = [&](const Piece::At& a) {
                uint32_t colour = 0;
                for (size_t i = 0; i < 4; i++) colour |= (uint32_t)std::lround(a.c[i]) << (8 * i);
                out.push_back({a.x, a.y, (float)to.x + place(a.s, s, to.w, p.wrap & 4, p.wrap & 1), (float)to.y + place(a.t, t, to.h, p.wrap & 8, p.wrap & 2), colour});
            };
            for (size_t k = 2; k < p.at.size(); k++) corner(p.at[0]), corner(p.at[k - 1]), corner(p.at[k]);
        }
    }
}

}  // namespace art
