// SPDX-License-Identifier: MIT
#include "figure.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace art {
namespace {

constexpr float kStep = 1 / 16.0f, kDegrees = 3.14159265f / 180, kFar = 1e5f;
constexpr uint32_t kMostShapes = 4096, kMostGroups = 8192, kMostMotions = 1024, kMostKeys = 4096, kMostCorners = 1 << 18, kMostSteps = 1 << 20;
constexpr int kDeep = 100, kFiner = 2, kMostPixels = 640;  // kFiner: points looked at along each side of a pixel
constexpr int64_t kMostWork = 100'000'000;                 // points looked at for one picture; only a damaged file needs more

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

float wrapped(float v, bool mirror, bool repeat) {
    if (mirror) {
        v = std::fabs(std::fmod(v, 2.0f));
        return v > 1 ? 2 - v : v;
    }
    return repeat ? v - std::floor(v) : v;
}

int cell(int i, int n, bool mirror, bool repeat) { return repeat && !mirror ? (i % n + n) % n : std::clamp(i, 0, n - 1); }

std::array<float, 4> texel(const Picture& p, float s, float t, uint32_t wrap) {
    const bool ms = wrap & 4, mt = wrap & 8, rs = wrap & 1, rt = wrap & 2;
    const float x = std::clamp(wrapped(s, ms, rs), -1.0f, 2.0f) * (float)p.w - 0.5f, y = std::clamp(wrapped(t, mt, rt), -1.0f, 2.0f) * (float)p.h - 0.5f;
    const int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
    const float fx = x - (float)x0, fy = y - (float)y0;
    std::array<float, 4> out{};
    for (int k = 0; k < 4; k++) {
        const float share = (k & 1 ? fx : 1 - fx) * (k & 2 ? fy : 1 - fy);
        const uint32_t v = p.pixels[(size_t)cell(y0 + (k >> 1), p.h, mt, rt) * p.w + cell(x0 + (k & 1), p.w, ms, rs)];
        for (int c = 0; c < 4; c++) out[c] += share * (float)(v >> (8 * c) & 0xFF) / 255;
    }
    return out;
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

std::unique_ptr<Figure> Figure::read(const Bytes& b, const Bytes& tpl) {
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
    f->textures_.resize(pictures(tpl));
    for (uint32_t i = 0; i < f->textures_.size(); i++)
        if (!picture(tpl, i, f->textures_[i])) return nullptr;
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
        if (part >= 1 || s.out == 90) {  // 90: at once
            now_.nodes[at] += by;
            continue;
        }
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
            for (const Corner& c : part.corners) {
                const Point& q = now_.points[c.point];
                const float x = p.at[0] * q.x + p.at[1] * q.y + p.at[2] * q.z + p.at[3], y = p.at[4] * q.x + p.at[5] * q.y + p.at[6] * q.z + p.at[7];
                if (!(std::fabs(x) < kFar && std::fabs(y) < kFar)) continue;
                if (first) box = {x, y, x, y};
                first = false;
                box = {std::min(box.left, x), std::min(box.bottom, y), std::max(box.right, x), std::max(box.top, y)};
            }
    return box;
}

Picture Figure::draw(const Box& from, float scale) const {
    Picture out;
    const float wide = std::ceil((from.right - from.left) * scale), tall = std::ceil((from.top - from.bottom) * scale);
    if (!(wide >= 1 && tall >= 1 && wide <= kMostPixels && tall <= kMostPixels)) return out;
    out.w = (int)wide;
    out.h = (int)tall;
    out.pixels.assign((size_t)out.w * out.h, 0);
    const int w = out.w * kFiner, h = out.h * kFiner;
    const float fine = scale * kFiner;
    std::vector<std::array<float, 4>> colour((size_t)w * h);
    std::vector<float> depth((size_t)w * h, -INFINITY);

    int64_t work = 0;
    struct At { float x, y, z, s, t; std::array<float, 4> c; };
    const auto triangle = [&](const At& a, const At& b, const At& c, const Picture* art, uint32_t wrap, uint32_t look, uint32_t hidden) {
        const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (!(std::fabs(area) > 1e-6f) || (hidden == 0 && area > 0) || (hidden == 1 && area < 0)) return;
        const int x0 = (int)std::clamp(std::floor(std::min({a.x, b.x, c.x})), 0.0f, (float)w), x1 = (int)std::clamp(std::ceil(std::max({a.x, b.x, c.x})), 0.0f, (float)w);
        const int y0 = (int)std::clamp(std::floor(std::min({a.y, b.y, c.y})), 0.0f, (float)h), y1 = (int)std::clamp(std::ceil(std::max({a.y, b.y, c.y})), 0.0f, (float)h);
        if ((work += (int64_t)(x1 - x0) * (y1 - y0)) > kMostWork) return;
        // the shares of a and b in a point change by the same amount from each point to the next
        const float whole = 1 / area, ux = (b.y - c.y) * whole, vx = (c.y - a.y) * whole;
        for (int y = y0; y < y1; y++) {
            const float px = (float)x0 + 0.5f, py = (float)y + 0.5f;
            const float u0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) * whole, v0 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) * whole;
            for (int x = x0; x < x1; x++) {
                const float u = u0 + (float)(x - x0) * ux, v = v0 + (float)(x - x0) * vx, r = 1 - u - v;
                if (u < 0 || v < 0 || r < 0) continue;
                const size_t i = (size_t)y * w + x;
                const float z = u * a.z + v * b.z + r * c.z;
                if (z < depth[i]) continue;
                std::array<float, 4> p;
                for (int k = 0; k < 4; k++) p[k] = u * a.c[k] + v * b.c[k] + r * c.c[k];
                if (art) {
                    const std::array<float, 4> q = texel(*art, u * a.s + v * b.s + r * c.s, u * a.t + v * b.t + r * c.t, wrap);
                    for (int k = 0; k < 4; k++) p[k] *= q[k];
                }
                if (look == 3) {
                    const float under = colour[i][3] * (1 - p[3]), all = p[3] + under;
                    if (all <= 0) continue;
                    for (int k = 0; k < 3; k++) colour[i][k] = (p[k] * p[3] + colour[i][k] * under) / all;
                    colour[i][3] = all;
                    continue;
                }
                if (look != 1 && p[3] < 0x80 / 255.0f) continue;
                colour[i] = {p[0], p[1], p[2], 1};
                depth[i] = z;
            }
        }
    };

    std::vector<At> corners;
    for (int pass = 0; pass < 3; pass++)
        for (const Placed& p : placed_) {
            const Shape& shape = shapes_[(size_t)p.shape];
            if ((shape.look == 3 ? 2 : shape.look == 2 ? 1 : 0) != pass) continue;
            for (const Part& part : shape.parts) {
                const Picture* art = nullptr;
                uint32_t wrap = 0;
                float cs = 1, sn = 0;
                Turn turn;
                if (part.texture >= 0) {
                    turn = now_.turns[(size_t)part.texture];
                    const Base& base = bases_[(size_t)part.texture];
                    const uint64_t name = (uint64_t)base.first + turn.add;
                    if (name >= names_.size() || names_[name] >= textures_.size()) continue;
                    art = &textures_[names_[name]];
                    wrap = base.wrap;
                    cs = std::cos(-turn.angle * kDegrees), sn = std::sin(-turn.angle * kDegrees);
                }
                size_t at = 0;
                for (const uint32_t n : part.fans) {
                    corners.clear();
                    bool whole = true;
                    for (uint32_t k = 0; k < n; k++) {
                        const Corner& c = part.corners[at + k];
                        const Point& q = now_.points[c.point];
                        At v;
                        v.x = (p.at[0] * q.x + p.at[1] * q.y + p.at[2] * q.z + p.at[3] - from.left) * fine;
                        v.y = (from.top - (p.at[4] * q.x + p.at[5] * q.y + p.at[6] * q.z + p.at[7])) * fine;
                        v.z = p.at[8] * q.x + p.at[9] * q.y + p.at[10] * q.z + p.at[11];
                        v.s = v.t = 0;
                        if (art) {
                            const float s = places_[c.place][0] * turn.scale_s + turn.move_s - 0.5f, t = places_[c.place][1] * turn.scale_t + turn.move_t - 0.5f;
                            v.s = cs * s - sn * t + 0.5f;
                            v.t = sn * s + cs * t + 0.5f;
                        }
                        for (int i = 0; i < 4; i++) v.c[i] = (float)(colours_[c.colour] >> (8 * i) & 0xFF) / 255;
                        whole &= std::fabs(v.x) < 1e6f && std::fabs(v.y) < 1e6f && std::fabs(v.z) < 1e6f && std::fabs(v.s) < 1e4f && std::fabs(v.t) < 1e4f;
                        corners.push_back(v);
                    }
                    for (uint32_t k = 2; k < n && whole; k++) triangle(corners[0], corners[k - 1], corners[k], art, wrap, shape.look, shape.hidden);
                    at += n;
                }
            }
        }

    for (int y = 0; y < out.h; y++)
        for (int x = 0; x < out.w; x++) {
            float sum[4] = {};
            for (int k = 0; k < kFiner * kFiner; k++) {
                const std::array<float, 4>& c = colour[(size_t)(y * kFiner + k / kFiner) * w + x * kFiner + k % kFiner];
                for (int i = 0; i < 3; i++) sum[i] += c[i] * c[3];
                sum[3] += c[3];
            }
            if (sum[3] <= 0) continue;
            uint32_t v = (uint32_t)std::lround(sum[3] / (kFiner * kFiner) * 255) << 24;
            for (int i = 0; i < 3; i++) v |= (uint32_t)std::lround(std::clamp(sum[i] / sum[3], 0.0f, 1.0f) * 255) << (8 * i);
            out.pixels[(size_t)y * out.w + x] = v;
        }
    return out;
}

}  // namespace art
