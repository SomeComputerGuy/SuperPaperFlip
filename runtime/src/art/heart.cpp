// SPDX-License-Identifier: MPL-2.0
#include "heart.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace art {
namespace {

constexpr float kPi = 3.14159265f;
constexpr int kFiner = 3;           // samples for a pixel in each direction
constexpr float kLife = 60, kWay = 5;  // the little hearts: frames, how far they come
constexpr int64_t kMostWork = 20'000'000;  // samples looked at for one picture; only a damaged file needs more
constexpr int kLittle = 4;          // in one turn
// where the glass reflects what: the game's matrix for the normals
constexpr float kReflect[2][3] = {{0.191068f, -0.0126312f, -0.057735f}, {-0.0126312f, 0.182137f, -0.0816496f}};
constexpr uint8_t kColors[kPureHearts][3] = {{0xEF, 0x3C, 0x38}, {0xFF, 0x86, 0x00}, {0xFF, 0xE7, 0x00}, {0x55, 0xCB, 0x30}, {0x00, 0xAA, 0xFB}, {0x30, 0x61, 0xF1}, {0x96, 0x5D, 0xFF}, {0xFF, 0xFF, 0xFF}};

struct Point {
    float x, y, z;
};
struct Corner {
    Point at, normal;
    float s, t;
};
struct Part {
    std::vector<Corner> corners;  // three for a triangle
    Picture texture;
    float alpha = 1, move_y = 0;
    bool glass = false;  // reflects
};

// The file: the starts of its tables, then these.
enum Table { kModels, kScenes, kKeys, kLists, kTextures, kMaterials, kMatrices, kMeshes, kParts, kNodes, kChannels, kCoords, kVectors, kPositions, kNormals };

class Reader {
public:
    Reader(const Bytes& file, const Bytes& textures) : f_(file), textures_(textures) {}

    // the parts of a scene, one of the pictures of `model`
    bool scene(const std::string& model, const std::string& name, std::vector<Part>& out) {
        constexpr uint32_t kModel = 44, kScene = 20, kMost = 64;
        // (a first line as long as each model says what the file is)
        for (uint64_t at = table(kModels) + kModel; at + kModel <= table(kScenes) && !f_.bad(); at += kModel) {
            if (f_.name(at, 16) != model) continue;
            const uint32_t first = f_.u32(at + 32), scenes = std::min(f_.u32(at + 36), kMost), root = f_.u32(at + 40);
            for (uint32_t i = 0; i < scenes; i++) {
                const uint64_t of = table(kScenes) + (uint64_t(first) + i) * kScene;
                if (f_.name(of, 16) == name) return left_ = 16, node(root, f_.u16(of + 16), out) && !f_.bad() && !out.empty();
            }
            return false;
        }
        return false;
    }

private:
    uint64_t table(int which) const { return f_.u32(4 * (uint64_t)which); }

    // it, those below it and those after it
    bool node(uint32_t root, uint16_t number, std::vector<Part>& out) {
        for (; number != 0xFFFF; number = f_.u16(table(kNodes) + (uint64_t(root) + number) * 20)) {
            if (!left_-- || f_.bad()) return false;
            const uint64_t at = table(kNodes) + (uint64_t(root) + number) * 20;
            const uint16_t child = f_.u16(at + 2), mesh = f_.u16(at + 4), matrix = f_.u16(at + 6);
            if (child != 0xFFFF && !node(root, child, out)) return false;
            if (mesh == 0xFFFF) continue;
            float m[12];
            for (int i = 0; i < 12; i++) m[i] = f_.f32(table(kMatrices) + matrix * 48 + 4 * i);
            const uint32_t first = f_.u16(table(kMeshes) + mesh * 6), parts = f_.u16(table(kMeshes) + mesh * 6 + 2);
            for (uint32_t i = 0; i < parts; i++)
                if (!left_-- || !part(first + i, m, out.emplace_back())) return false;
        }
        return true;
    }

    bool part(uint32_t number, const float (&m)[12], Part& out) {
        const uint64_t at = table(kParts) + number * 8, material = table(kMaterials) + f_.u16(at) * 16;
        const uint16_t flags = f_.u16(at + 2);
        const uint32_t texture = f_.u16(table(kTextures) + f_.u16(material + 12) * 28);
        out.glass = flags & 2;
        out.alpha = f_.u8(material + 3) / 255.0f;
        if (!(flags & 1) || !(flags & 8) || (flags & 4) || !picture(textures_, texture, out.texture)) return false;
        uint64_t p = table(kLists) + f_.u32(at + 4);
        const uint64_t end = p + 32 + std::min<uint32_t>(f_.u32(p), 1 << 16);
        p += 32;
        const int step = out.glass ? 6 : 4;
        while (p < end && !f_.bad()) {
            const uint8_t command = f_.u8(p++);
            if (!command) continue;
            const int count = f_.u16(p);
            p += 2;
            if (p + uint64_t(count) * step > end) return false;
            const auto corner = [&](int i) {
                const uint64_t v = p + uint64_t(i) * step, a = table(kPositions) + f_.u16(v) * 6, c = table(kCoords) + f_.u16(v + step - 2) * 8;
                const float x = coordinate(a), y = coordinate(a + 2), z = coordinate(a + 4);
                Corner k{{m[0] * x + m[1] * y + m[2] * z + m[3], m[4] * x + m[5] * y + m[6] * z + m[7], m[8] * x + m[9] * y + m[10] * z + m[11]}, {}, f_.f32(c), f_.f32(c + 4)};
                if (out.glass) {
                    const uint64_t n = table(kNormals) + f_.u16(v + 2) * 3;
                    k.normal = {(int8_t)f_.u8(n) / 64.0f, (int8_t)f_.u8(n + 1) / 64.0f, (int8_t)f_.u8(n + 2) / 64.0f};
                }
                return k;
            };
            const int kind = command & 0xF8;
            if (kind != 0xA0 && kind != 0x98 && kind != 0x90) return false;
            for (int i = 0; i + 2 < count; i += kind == 0x90 ? 3 : 1) {  // a fan, a strip or single ones
                const bool turned = kind == 0x98 && i & 1;
                for (const int c : {kind == 0xA0 ? 0 : turned ? i + 1 : i, turned ? i : i + 1, i + 2}) out.corners.push_back(corner(c));
            }
            p += uint64_t(count) * step;
        }
        return !f_.bad() && !out.corners.empty();
    }

    float coordinate(uint64_t at) const { return (int16_t)f_.u16(at) / 64.0f; }

    const Bytes &f_, &textures_;
    int left_ = 0;  // nodes and parts that may still come: the file may lead in a circle
};

// Looks up a picture between its points.
struct Look {
    float c[3];
};
Look look(const Picture& p, float s, float t) {
    const auto place = [](float v, int size, bool repeat, int& from, int& to) {
        v = v * (float)size - 0.5f;
        const float low = std::floor(v);
        const auto in = [&](int i) { return repeat ? ((i % size) + size) % size : std::clamp(i, 0, size - 1); };
        from = in((int)low), to = in((int)low + 1);
        return v - low;
    };
    int x0, x1, y0, y1;
    const float fx = place(std::clamp(s, -64.0f, 64.0f), p.w, p.repeat_s, x0, x1), fy = place(std::clamp(t, -64.0f, 64.0f), p.h, p.repeat_t, y0, y1);
    Look r;
    for (int i = 0; i < 3; i++) {
        const auto at = [&](int x, int y) { return (float)(p.pixels[(size_t)(y * p.w + x)] >> (8 * i) & 0xFF) / 255; };
        r.c[i] = std::lerp(std::lerp(at(x0, y0), at(x1, y0), fx), std::lerp(at(x0, y1), at(x1, y1), fx), fy);
    }
    return r;
}

// What a sample shows, for a heart of any colour: own + colour * tint
struct Sample {
    float own[3] = {}, tint = 0, alpha = 0, depth = -1e9f;
};

enum class Side { Both, Back, Front };

class Canvas {
public:
    Canvas(int wide, int tall, float scale, float middle) : w_(wide * kFiner), h_(tall * kFiner), scale_(scale * kFiner), middle_(middle), samples_((size_t)(w_ * h_)) {}

    // turned by `degrees` about its height, then moved
    void draw(const Part& part, const Picture& reflection, float degrees, float x, float y, float stretch, float shift, Side side) {
        const float cs = std::cos(degrees * kPi / 180), sn = std::sin(degrees * kPi / 180);
        const auto turned = [&](const Point& p) { return Point{cs * p.x + sn * p.z, p.y, -sn * p.x + cs * p.z}; };
        const bool solid = side == Side::Both;
        for (size_t i = 0; i + 2 < part.corners.size(); i += 3) {
            struct Seen {
                float x, y, z, s, t, u, v;
            } c[3];
            for (int k = 0; k < 3; k++) {
                const Corner& from = part.corners[i + (size_t)k];
                const Point p = turned(from.at), n = turned(from.normal);
                c[k] = {(float)w_ / 2 + (p.x + x) * scale_, (float)h_ / 2 - (p.y + y - middle_) * scale_, p.z, from.s, from.t * stretch + shift,
                        kReflect[0][0] * n.x + kReflect[0][1] * n.y + kReflect[0][2] * n.z + 0.5f, kReflect[1][0] * n.x + kReflect[1][1] * n.y + kReflect[1][2] * n.z + 0.5f};
            }
            const float area = (c[1].x - c[0].x) * (c[2].y - c[0].y) - (c[2].x - c[0].x) * (c[1].y - c[0].y);
            if (std::abs(area) < 1e-6f || (side == Side::Front && area < 0) || (side == Side::Back && area > 0)) continue;
            const auto edge = [](float v, int most) { return (int)std::clamp(v, 0.0f, (float)most); };
            const int x0 = edge(std::floor(std::min({c[0].x, c[1].x, c[2].x})), w_), x1 = edge(std::ceil(std::max({c[0].x, c[1].x, c[2].x})), w_);
            const int y0 = edge(std::floor(std::min({c[0].y, c[1].y, c[2].y})), h_), y1 = edge(std::ceil(std::max({c[0].y, c[1].y, c[2].y})), h_);
            if ((work_ += (int64_t)(x1 - x0) * (y1 - y0) + 1) > kMostWork) return;
            for (int py = y0; py < y1; py++)
                for (int px = x0; px < x1; px++) {
                    const float fx = (float)px + 0.5f, fy = (float)py + 0.5f;
                    const auto across = [&](const Seen& a, const Seen& b) { return ((b.x - a.x) * (fy - a.y) - (b.y - a.y) * (fx - a.x)) / area; };
                    const float k2 = across(c[0], c[1]), k0 = across(c[1], c[2]), k1 = 1 - k0 - k2;
                    // an edge belongs to one of its two triangles
                    if (k0 < 0 || k1 <= 0 || k2 < 0) continue;
                    const auto at = [&](float Seen::*m) { return k0 * c[0].*m + k1 * c[1].*m + k2 * c[2].*m; };
                    Sample& to = samples_[(size_t)(py * w_ + px)];
                    const float z = at(&Seen::z);
                    if (z < to.depth) continue;
                    const Look texture = look(part.texture, at(&Seen::s), at(&Seen::t));
                    if (solid) {
                        to = {{texture.c[0], texture.c[1], texture.c[2]}, 0, 1, z};
                        continue;
                    }
                    const float shine = part.glass ? look(reflection, at(&Seen::u), at(&Seen::v)).c[0] : 0, a = std::min(1.0f, part.alpha * texture.c[0] + shine);
                    // the console adds the shine to the colour and stops at white; this comes near to it for all colours at once
                    for (float& o : to.own) o = o * (1 - a) + shine * a;
                    to.tint = to.tint * (1 - a) + (1 - shine) * a;
                    to.alpha = to.alpha * (1 - a) + a;
                }
        }
    }

    bool whole() const { return work_ <= kMostWork; }

    // one sample for each pixel; then picture() for each colour
    void shrink() {
        constexpr float kPart = 1.0f / (kFiner * kFiner);
        std::vector<Sample> small((size_t)(w_ / kFiner * (h_ / kFiner)));
        for (int y = 0; y < h_; y++)
            for (int x = 0; x < w_; x++) {
                const Sample& from = samples_[(size_t)(y * w_ + x)];
                Sample& to = small[(size_t)(y / kFiner * (w_ / kFiner) + x / kFiner)];
                for (int k = 0; k < 3; k++) to.own[k] += from.own[k] * kPart;
                to.tint += from.tint * kPart, to.alpha += from.alpha * kPart;
            }
        samples_ = std::move(small);
        w_ /= kFiner, h_ /= kFiner;
    }

    Picture picture(const uint8_t (&color)[3]) const {
        Picture p;
        p.w = w_, p.h = h_;
        p.pixels.resize(samples_.size());
        for (size_t i = 0; i < samples_.size(); i++) {
            const Sample& s = samples_[i];
            if (s.alpha <= 0) continue;
            const float more = 255 / s.alpha;
            uint32_t v = (uint32_t)(std::min(1.0f, s.alpha) * 255 + 0.5f) << 24;
            for (int k = 0; k < 3; k++) v |= (uint32_t)(std::min(255.0f, (s.own[k] + s.tint * (float)color[k] / 255) * more) + 0.5f) << (8 * k);
            p.pixels[i] = v;
        }
        return p;
    }

private:
    int w_, h_;
    float scale_, middle_;
    int64_t work_ = 0;
    std::vector<Sample> samples_;
};

}  // namespace

struct HeartArt::Parts {
    std::vector<Part> glass, core, little;
    Picture reflection;
    float scale = 1, middle = 0;
};

HeartArt::HeartArt(const Bytes& models, const Bytes& textures, int wide, int tall) : wide_(wide), tall_(tall) {
    auto p = std::make_unique<Parts>();
    Reader reader(models, textures);
    std::vector<Part> reflected;  // what the game's glass reflects
    if (!reader.scene("pure_heart", "A", p->glass) || !reader.scene("pure_heart", "B", p->core) || !reader.scene("pure_heart", "C", p->little) ||
        !reader.scene("system", "EnvSpeculer0", reflected)) return;
    p->reflection = std::move(reflected[0].texture);
    float side = 0, low = 1e9f, high = -1e9f;
    for (const Part& part : p->glass)
        for (const Corner& c : part.corners) side = std::max(side, std::hypot(c.at.x, c.at.z)), low = std::min(low, c.at.y), high = std::max(high, c.at.y);
    if (!(side > 0 && side < 1e4f && high > low && high - low < 1e4f)) return;
    p->scale = std::min((float)wide / (2 * side), (float)tall / (high - low));
    p->middle = (low + high) / 2;
    parts_ = std::move(p);
}

HeartArt::~HeartArt() = default;

std::array<Picture, kPureHearts> HeartArt::at(float frame) const {
    const float turn = 2 * frame;
    const Picture& reflection = parts_->reflection;
    Canvas canvas(wide_, tall_, parts_->scale, parts_->middle);
    for (const Part& p : parts_->glass) canvas.draw(p, reflection, turn, 0, 0, 1, 0, Side::Back);
    for (const Part& p : parts_->core) canvas.draw(p, reflection, turn, 0, 0, 1, -frame / kHeartTurn, Side::Both);
    for (const Part& p : parts_->glass) canvas.draw(p, reflection, turn, 0, 0, 1, 0, Side::Front);
    for (int n = 0; n < kLittle; n++) {
        const float age = std::fmod(frame + kHeartTurn * (float)n / kLittle, kHeartTurn), way = age / kLife, to = 2.4f * (float)n + 0.6f;
        if (age >= kLife) continue;
        for (const Part& p : parts_->little) canvas.draw(p, reflection, 0, kWay * way * std::cos(to), kWay * way * std::sin(to), 1 - way, way, Side::Front);
    }
    std::array<Picture, kPureHearts> all;
    if (!canvas.whole()) return all;
    canvas.shrink();
    for (size_t c = 0; c < all.size(); c++) all[c] = canvas.picture(kColors[c]);
    return all;
}

}  // namespace art
