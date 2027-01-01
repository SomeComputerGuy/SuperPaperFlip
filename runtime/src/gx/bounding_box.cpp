// SPDX-License-Identifier: MPL-2.0
#include "gx/bounding_box.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <span>

#include "gx/hash.h"

namespace gx {
namespace {

constexpr uint32_t bits(uint32_t v, int at, int n) { return v >> at & ((1u << n) - 1); }
float number(uint32_t word) { return std::bit_cast<float>(word); }

// Position in 1/16 pixels, as the distance to the place in a pixel where the chip looks.
int64_t fixed(double v) { return int64_t(std::floor(v * 16 + 0.5)) - 9; }
constexpr int kBlocks[] = {128, 16};  // pixels
constexpr int kWorthBlocks = 1024;    // pixels of a triangle's rectangle from which on blocks are asked first
constexpr uint32_t kSquare = 16;      // texels; no picture has more than 64 squares in a row
constexpr double kFewTexels = 160;    // of a block, otherwise the whole picture counts
// A part of a colour between the corners; an even one stays what it is, however the sum was rounded.
int level(double v) { return int(std::clamp(v + 1. / 4096, 0., 255.)); }
int first_pixel(int64_t v) { return int((v + 15) >> 4); }

bool compare(uint32_t how, int a, int b) {
    switch (how) {
        case 0: return false;
        case 1: return a < b;
        case 2: return a == b;
        case 3: return a <= b;
        case 4: return a > b;
        case 5: return a != b;
        case 6: return a >= b;
        default: return true;
    }
}

int64_t wrapped(int64_t v, uint32_t how, int64_t n) {
    if (uint64_t(v) < uint64_t(n)) return v;
    if (how == 0) return std::clamp<int64_t>(v, 0, n - 1);
    const int64_t in = ((v % n) + n) % n;
    return how == 1 || ((v - in) / n & 1) == 0 ? in : n - 1 - in;
}

}  // namespace

// What decides about a pixel's alpha, taken from the registers.
struct BoundingBox::Shading {
    struct Stage {
        int texel, color;  // which of the inputs, or -1
        uint8_t in[4], bias, shift, to;
        bool minus, clamp;
        int constant;
    } stages[16];
    // one part of a texture or of a colour
    struct Input {
        const Picture* picture;  // none: a colour
        uint32_t filter;
        uint8_t from, part;
        int value;
        double plane[3][3];  // at the first pixel, for a step right, for a step down
        bool same_as(const Input& o) const { return picture == o.picture && filter == o.filter && from == o.from && part == o.part; }
    } inputs[32];
    int input_count;
    bool known, passed;  // the answer for the values of the pixel before
    int count;
    int start[4];
    uint32_t test;
    // how many of the values below n of input `varies` pass, with these values of the others
    int varies;
    int others[32];
    uint16_t passing[257];
};

BoundingBox::BoundingBox(const Memory& memory) : memory_(memory), shading_(std::make_unique<Shading>()) {}
BoundingBox::~BoundingBox() = default;

void BoundingBox::add(int x, int y) {
    box_.left = std::min<uint16_t>(box_.left, uint16_t(x & ~1));
    box_.right = std::max<uint16_t>(box_.right, uint16_t(x | 1));
    box_.top = std::min<uint16_t>(box_.top, uint16_t(y & ~1));
    box_.bottom = std::max<uint16_t>(box_.bottom, uint16_t(y | 1));
}

void BoundingBox::action(const Registers& r, uint8_t reg, uint32_t value) {
    if (reg == bp::kBoxLeftRight) on_ = true, box_.left = uint16_t(bits(value, 0, 10)), box_.right = uint16_t(bits(value, 10, 10));
    if (reg == bp::kBoxTopBottom) on_ = true, box_.top = uint16_t(bits(value, 0, 10)), box_.bottom = uint16_t(bits(value, 10, 10));
    if (reg == bp::kPaletteLoad) palettes_.load(memory_, r.bp(bp::kPaletteSource) << 5, value);
    if (reg == bp::kTexturePreload) preloaded_.load(memory_, r, value);
    if (reg != bp::kCopy || !bits(value, 14, 1)) return;
    on_ = false;
    if (texels_ > 4u << 20) pictures_.clear(), texels_ = 0;
}

void BoundingBox::draw(const Registers& r, const Draw& d) {
    if (!on_ || d.count < 3 || d.primitive >= Primitive::Lines) return;
    const uint32_t cull = bits(r.bp(bp::kGenMode), 14, 2);
    if (cull == 3) return;

    const int ox = int(bits(r.bp(bp::kScissorOffset), 0, 10) * 2), oy = int(bits(r.bp(bp::kScissorOffset), 10, 10) * 2);
    const uint32_t from = r.bp(bp::kScissorTopLeft), to = r.bp(bp::kScissorBottomRight);
    scissor_[0] = std::max(int(bits(from, 12, 11)) - ox, 0);
    scissor_[1] = std::max(int(bits(from, 0, 11)) - oy, 0);
    scissor_[2] = std::min(int(bits(to, 12, 11)) - ox + 1, 640);
    scissor_[3] = std::min(int(bits(to, 0, 11)) - oy + 1, 528);
    if (scissor_[0] >= box_.left && scissor_[2] <= box_.right + 1 && scissor_[1] >= box_.top && scissor_[3] <= box_.bottom + 1) return;
    const uint32_t* v = r.xf_words(xf::kViewport);
    viewport_[0] = number(v[0]), viewport_[1] = number(v[1]), viewport_[2] = double(number(v[3])) - ox, viewport_[3] = double(number(v[4])) - oy;

    reader_.set_format(r, d.format);
    if (reader_.error) return;
    words_.resize(size_t(d.count) * reader_.words);
    std::array<ArrayUse, kArrays> used;
    std::string why;
    const int count = decode_vertices(reader_, memory_, d.vertices, d.count, words_.data(), used, why);
    if (count < 3) return;
    count_ = uint32_t(count);

    const uint32_t* p = r.xf_words(xf::kProjection);
    const double pr[6] = {number(p[0]), number(p[1]), number(p[2]), number(p[3]), number(p[4]), number(p[5])};
    corners_.resize(count_);
    const uint32_t place = layout_offset(reader_.layout, part::kPosition);
    for (uint32_t i = 0; i < count_; ++i) {
        const uint32_t* in = &words_[size_t(i) * reader_.words];
        const uint32_t row = bits(reader_.matrix_bits & 1 ? in[0] : r.xf(xf::kMatrixIndex0), 0, 6);
        double at[3];
        for (uint32_t k = 0; k < 3; ++k) {
            at[k] = number(r.xf((row + k) * 4 + 3));
            for (uint32_t j = 0; j < 3; ++j) at[k] += double(number(r.xf((row + k) * 4 + j))) * number(in[place + j]);
        }
        Corner& c = corners_[i];
        const double z = at[2];
        if (p[6] & 1) c = {pr[0] * at[0] + pr[1], pr[2] * at[1] + pr[3], pr[4] * z + pr[5], 1, {}};
        else c = {pr[0] * at[0] + pr[1] * z, pr[2] * at[1] + pr[3] * z, pr[4] * z + pr[5], -z, {}};
    }

    const uint32_t test = r.bp(bp::kAlphaTest), a = bits(test, 16, 3), b = bits(test, 19, 3), join = bits(test, 22, 2);
    alpha_tested_ = !((join == 0 && a == 7 && b == 7) || (join == 1 && (a == 7 || b == 7)));
    prepared_ = doubtful_ = false;

    const uint32_t n = count_;
    auto one = [&](uint32_t i, uint32_t j, uint32_t k) { const uint32_t t[3] = {i, j, k}; triangle(r, t); };
    switch (d.primitive) {
        case Primitive::Quads:
        case Primitive::Quads2:
            for (uint32_t i = 0; i + 3 < n; i += 4) one(i, i + 1, i + 2), one(i, i + 2, i + 3);
            break;
        case Primitive::Triangles:
            for (uint32_t i = 0; i + 2 < n; i += 3) one(i, i + 1, i + 2);
            break;
        case Primitive::Strip:
            for (uint32_t i = 0; i + 2 < n; ++i) i & 1 ? one(i + 1, i, i + 2) : one(i, i + 1, i + 2);
            break;
        default:
            for (uint32_t i = 1; i + 1 < n; ++i) one(0, i, i + 1);
    }
    unsure_ += doubtful_;
}

void BoundingBox::triangle(const Registers& r, const uint32_t corners[3]) {
    // cut at the near and the far plane
    Corner poly[2][8];
    int n = 3, now = 0;
    for (int i = 0; i < 3; ++i) {
        poly[0][i] = corners_[corners[i]];
        poly[0][i].part[i] = 1;
    }
    const auto side = [](const Corner& c, int plane) { return plane == 0 ? c.z + c.w : plane == 1 ? -c.z : c.w - 1e-6; };
    for (int plane = 0; plane < 3; ++plane) {
        const Corner* in = poly[now];
        Corner* out = poly[now ^ 1];
        int m = 0;
        for (int i = 0; i < n; ++i) {
            const Corner &a = in[(i + n - 1) % n], &b = in[i];
            const double fa = side(a, plane), fb = side(b, plane);
            if ((fa >= 0) != (fb >= 0)) {
                const double t = fa / (fa - fb);
                const auto mix = [t](double x, double y) { return x + (y - x) * t; };
                out[m++] = {mix(a.x, b.x), mix(a.y, b.y), mix(a.z, b.z), mix(a.w, b.w), {mix(a.part[0], b.part[0]), mix(a.part[1], b.part[1]), mix(a.part[2], b.part[2])}};
            }
            if (fb >= 0) out[m++] = b;
        }
        if (m < 3) return;
        n = m, now ^= 1;
    }
    Corner* c = poly[now];
    for (int i = 0; i < n; ++i) c[i].x = c[i].x / c[i].w * viewport_[0] + viewport_[2], c[i].y = c[i].y / c[i].w * viewport_[1] + viewport_[3];
    double area = 0;
    for (int i = 0; i < n; ++i) area += c[(i + n - 1) % n].x * c[i].y - c[i].x * c[(i + n - 1) % n].y;
    const uint32_t cull = bits(r.bp(bp::kGenMode), 14, 2);
    if (!(area != 0) || (cull & 1 && area < 0) || (cull & 2 && area > 0)) return;
    for (int i = 1; i + 1 < n; ++i) {
        const Corner* const t[3] = {&c[0], &c[i], &c[i + 1]};
        fill(r, t, corners);
    }
}

void BoundingBox::fill(const Registers& r, const Corner* const t[3], const uint32_t corners[3]) {
    int64_t X[3], Y[3];
    for (int i = 0; i < 3; ++i) {
        if (!(std::abs(t[i]->x) < 1e6 && std::abs(t[i]->y) < 1e6)) return;
        X[i] = fixed(t[i]->x), Y[i] = fixed(t[i]->y);
    }
    const int x0 = std::max(first_pixel(std::min({X[0], X[1], X[2]})), scissor_[0]), x1 = std::min(first_pixel(std::max({X[0], X[1], X[2]})), scissor_[2]);
    const int y0 = std::max(first_pixel(std::min({Y[0], Y[1], Y[2]})), scissor_[1]), y1 = std::min(first_pixel(std::max({Y[0], Y[1], Y[2]})), scissor_[3]);
    if (x0 >= x1 || y0 >= y1) return;
    if (x0 >= box_.left && x1 <= box_.right + 1 && y0 >= box_.top && y1 <= box_.bottom + 1) return;  // cannot enlarge it
    const int64_t turn = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
    if (!turn) return;

    // inside: on the right side of each edge; a pixel on an edge belongs to the triangle below it or right of it
    int64_t start[3], right[3], down[3];
    for (int i = 0; i < 3; ++i) {
        const int a = turn > 0 ? 2 - i : i, b = turn > 0 ? (4 - i) % 3 : (i + 1) % 3;
        const int64_t dx = X[a] - X[b], dy = Y[a] - Y[b];
        const int64_t c = dy * X[a] - dx * Y[a] + (dy < 0 || (dy == 0 && dx > 0) ? 1 : 0);
        start[i] = c + dx * (int64_t(y0) << 4) - dy * (int64_t(x0) << 4);
        right[i] = -dy * 16, down[i] = dx * 16;
    }
    const double ax = t[0]->x, ay = t[0]->y, bx = t[1]->x - ax, by = t[1]->y - ay, cx = t[2]->x - ax, cy = t[2]->y - ay, det = bx * cy - cx * by;
    if (alpha_tested_ && !prepared_) prepare(r), prepared_ = true;
    // How near a pixel is to each corner grows evenly over the screen, and so does everything taken from the corners:
    // colours as they are, coordinates when divided by the depth, which their third number then takes out again.
    Shading& s = *shading_;
    if (alpha_tested_ && !doubtful_) {
        const double px = x0 + 9 / 16. - ax, py = y0 + 9 / 16. - ay;
        double share[3][3];  // at the first pixel, for a step right, for a step down
        share[0][1] = (px * cy - cx * py) / det, share[0][2] = (bx * py - px * by) / det, share[0][0] = 1 - share[0][1] - share[0][2];
        share[1][1] = cy / det, share[1][2] = -by / det, share[1][0] = -share[1][1] - share[1][2];
        share[2][1] = -cx / det, share[2][2] = bx / det, share[2][0] = -share[2][1] - share[2][2];
        for (Shading::Input& in : std::span(s.inputs, size_t(s.input_count))) {
            for (int n = 0; n < (in.picture ? 3 : 1); ++n) {
                double at[3] = {};
                for (int i = 0; i < 3; ++i) {
                    for (int k = 0; k < 3; ++k) at[i] += t[i]->part[k] * (in.picture ? coords_[in.from][corners[k] * size_t(3) + size_t(n)] : colors_[in.from][corners[k] * size_t(4) + in.part]);
                    if (in.picture) at[i] /= t[i]->w;
                }
                for (int step = 0; step < 3; ++step) in.plane[n][step] = share[step][0] * at[0] + share[step][1] * at[1] + share[step][2] * at[2];
            }
        }
    }
    const bool tested = alpha_tested_ && !doubtful_, in_blocks = tested && (x1 - x0) * (y1 - y0) >= kWorthBlocks;
    if (in_blocks) {
        if (block(s, 0, 0, x1 - x0, y1 - y0) == Answer::None) return;
        for (int n = 0; n < 2; ++n) blocks_[n].assign(size_t((x1 - x0) / kBlocks[n] + 1) * size_t((y1 - y0) / kBlocks[n] + 1), Answer::Unknown);
    }
    // Is the pixel drawn? If not, `from` and `to` become the pixels of its row around it, up to before `to`, that are not drawn either.
    const auto drawn = [&](int64_t x, int y, int64_t& from, int64_t& to) {
        from = x, to = x + 1;
        if (!tested) return true;
        for (int n = 0; n < 2 && in_blocks; ++n) {
            const int size = kBlocks[n], bx = int(x - x0) / size, by = (y - y0) / size;
            Answer& a = blocks_[n][size_t(by) * size_t((x1 - x0) / size + 1) + size_t(bx)];
            if (a == Answer::Unknown) a = block(s, bx * size, by * size, size, size);
            if (a == Answer::All) return true;
            if (a == Answer::None) return from = x0 + bx * size, to = from + size, false;
        }
        return passes(s, int(x) - x0, y - y0);
    };
    // the pixels of a row inside the triangle: from the first up to before the second
    const auto row = [&](int y) {
        int64_t from = x0, to = x1;
        for (int i = 0; i < 3; ++i) {
            const int64_t here = start[i] + down[i] * (y - y0);
            if (right[i] > 0) from = std::max(from, x0 + (here > 0 ? 0 : -here / right[i] + 1));
            else if (right[i] < 0) to = std::min(to, x0 + (here > 0 ? (here - 1) / -right[i] + 1 : 0));
            else if (here <= 0) to = from;
        }
        return std::pair(from, to);
    };
    // Only the outermost pixels can enlarge the box, so they are looked for from outside: the highest row, the lowest
    // row, and then in every row what is left and right of the box.
    const auto any = [&](int y) {
        const auto [from, to] = row(y);
        for (int64_t x = from, before, after; x < to; x = after)
            if (drawn(x, y, before, after)) return add(int(x), y), true;
        return false;
    };
    int first = y0, last = y1 - 1;
    while (first <= last && first < box_.top && !any(first)) ++first;
    while (last >= first && last > box_.bottom && !any(last)) --last;
    for (int y = first; y <= last; ++y) {
        const auto [from, to] = row(y);
        for (int64_t x = from, before, after; x < std::min<int64_t>(to, box_.left); x = after)
            if (drawn(x, y, before, after)) add(int(x), y);
        for (int64_t x = to - 1, before, after; x >= std::max<int64_t>(from, box_.right + 1); x = before - 1)
            if (drawn(x, y, before, after)) add(int(x), y);
    }
}

const BoundingBox::Picture* BoundingBox::picture(const Registers& r, unsigned unit) {
    const uint32_t image = r.texture(unit, 2), address = bits(r.texture(unit, 5), 0, 24) << 5;
    const uint32_t width = bits(image, 0, 10) + 1, height = bits(image, 10, 10) + 1, kind = bits(image, 20, 4), palette_kind = bits(r.texture(unit, 6), 10, 2);
    if (!texture_format_exists(kind) || palette_kind > 2) return nullptr;
    const TextureFormat format = TextureFormat(kind);
    const uint32_t size = texture_level_bytes(format, width, height), entries = palette_entries(format);
    if (bring_ && !preloaded(r, unit)) bring_(address, size);
    const uint8_t* data = preloaded(r, unit) ? preloaded_.read(r, unit, format, width, height, 1, size) : memory_.at(address, size);
    if (!data) return nullptr;
    const uint8_t* palette = entries ? palettes_.read(bits(r.texture(unit, 6), 0, 10), entries) : nullptr;
    const uint64_t k[3] = {hash64(data, size), palette ? hash64(palette, entries * 2) : 0, uint64_t(image) << 32 | palette_kind};
    const auto [i, added] = pictures_.try_emplace(hash64(k, sizeof k));
    if (added) {
        i->second = {width, height, std::vector<uint32_t>(size_t(width) * height), 0, {}, {}};
        texels_ += i->second.texels.size();
        decode_texture(format, width, height, data, palette, PaletteFormat(palette_kind), i->second.texels.data());
        find_ranges(i->second);
    }
    return &i->second;
}

void BoundingBox::prepare(const Registers& r) {
    // texture coordinates
    const uint32_t coords = std::min(bits(r.xf(xf::kTexGenCount), 0, 4), 8u);
    const auto row = [&](uint32_t first, uint32_t n, const double in[3]) {
        const uint32_t at = first + n * 4;
        return number(r.xf(at)) * in[0] + number(r.xf(at + 1)) * in[1] + number(r.xf(at + 2)) * in[2] + number(r.xf(at + 3));
    };
    for (uint32_t i = 0; i < coords; ++i) {
        const uint32_t how = r.xf(xf::kTexGen + i), source = bits(how, 7, 5);
        const bool three = bits(how, 1, 1), whole = bits(how, 2, 1);
        const uint16_t bit = source == 0 ? part::kPosition : source == 1 ? part::kNormal : source >= 5 && source < 13 ? uint16_t(part::kCoord0 << (source - 5)) : 0;
        if (bits(how, 4, 3) || !bit) doubtful_ = true;  // made from a colour or a light
        const bool there = reader_.layout & bit;
        const uint32_t place = there ? layout_offset(reader_.layout, bit) : 0;
        const uint32_t post = r.xf(xf::kPostTexGen + i);
        const double width = bits(r.bp(bp::kTexCoordScale + 2 * i), 0, 16) + 1, height = bits(r.bp(bp::kTexCoordScale + 2 * i + 1), 0, 16) + 1;
        coords_[i].resize(size_t(count_) * 3);
        for (uint32_t v = 0; v < count_; ++v) {
            const uint32_t* w = &words_[size_t(v) * reader_.words];
            double in[3] = {there ? number(w[place]) : 0, there ? number(w[place + 1]) : 0, there && source < 2 && whole ? number(w[place + 2]) : 1};
            const uint32_t k = i + 1, own = reader_.matrix_bits >> k & 1;
            const uint32_t matrix = (own ? w[k / 5] >> k % 5 * 6 : r.xf(xf::kMatrixIndex0 + k / 5) >> k % 5 * 6) & 63;
            double out[3] = {row(matrix * 4, 0, in), row(matrix * 4, 1, in), three ? row(matrix * 4, 2, in) : 1};
            if (r.xf(xf::kPostTransform) & 1) {
                if (bits(post, 8, 1)) {
                    const double length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
                    if (length > 0) for (double& o : out) o /= length;
                }
                const uint32_t first = xf::kPostMatrices + bits(post, 0, 6) * 4;
                std::memcpy(in, out, sizeof in);
                for (uint32_t n = 0; n < 3; ++n) out[n] = row(first, n, in);
            }
            double* to = &coords_[i][size_t(v) * 3];
            to[0] = out[0] * width, to[1] = out[1] * height, to[2] = out[2];
        }
    }

    // colours, without light
    for (uint32_t i = 0; i < 2; ++i) {
        const bool there = reader_.layout & part::kColor0 << i;
        const uint32_t place = there ? layout_offset(reader_.layout, uint16_t(part::kColor0 << i)) : 0, material = r.xf(xf::kMaterial + i);
        colors_[i].resize(size_t(count_) * 4);
        for (uint32_t v = 0; v < count_; ++v) {
            const uint32_t word = there ? words_[size_t(v) * reader_.words + place] : ~0u;
            for (uint32_t k = 0; k < 4; ++k) {
                const bool own = r.xf((k == 3 ? xf::kAlphaControl : xf::kColorControl) + i) & 1;
                colors_[i][size_t(v) * 4 + k] = own ? bits(word, int(k * 8), 8) : bits(material, int(24 - k * 8), 8);
            }
        }
    }

    // the alpha half of the TEV stages
    Shading& s = *shading_;
    s.count = int(bits(r.bp(bp::kGenMode), 10, 4)) + 1;
    s.test = r.bp(bp::kAlphaTest);
    for (unsigned i = 0; i < 4; ++i) s.start[i] = int(bits(r.tev_color(2 * i), 12, 11) ^ 0x400) - 0x400;
    const auto swap = [&](uint32_t table, uint32_t part) { return bits(r.bp(bp::kTevSwapAndConstants + 2 * table + (part >> 1)), part & 1 ? 2 : 0, 2); };
    s.input_count = 0, s.known = false, s.varies = -1;
    const auto input = [&](const Shading::Input& in) {
        int i = 0;
        while (i < s.input_count && !s.inputs[i].same_as(in)) ++i;
        if (i == s.input_count) s.inputs[s.input_count++] = in;
        return i;
    };
    for (int i = 0; i < s.count; ++i) {
        const uint32_t alpha = r.bp(bp::kTevColorIn + 2 * unsigned(i) + 1), order = r.bp(bp::kTevOrder + unsigned(i) / 2) >> (i & 1 ? 12 : 0);
        Shading::Stage& t = s.stages[i];
        t = {};
        for (int k = 0; k < 4; ++k) t.in[k] = uint8_t(bits(alpha, 13 - 3 * k, 3));
        t.bias = uint8_t(bits(alpha, 16, 2)), t.minus = bits(alpha, 18, 1), t.clamp = bits(alpha, 19, 1), t.shift = uint8_t(bits(alpha, 20, 2)), t.to = uint8_t(bits(alpha, 22, 2));
        const auto uses = [&](uint8_t what) { return std::find(t.in, t.in + 4, what) != t.in + 4; };
        t.texel = t.color = -1;
        if (bits(order, 6, 1) && uses(4) && coords) {
            const Picture* of = picture(r, bits(order, 0, 3));
            if (of) t.texel = input({of, r.texture(bits(order, 0, 3), 0) & 31, uint8_t(std::min(bits(order, 3, 3), coords - 1)), uint8_t(swap(bits(alpha, 2, 2), 3)), 0, {}});
            if (!of || bits(r.bp(bp::kIndirectStage + unsigned(i)), 0, 24)) doubtful_ = true;
        }
        if (uses(5)) {
            const uint32_t channel = bits(order, 7, 3), part = swap(bits(alpha, 0, 2), 3);
            if (channel < 2) t.color = input({nullptr, 0, uint8_t(channel), uint8_t(part), 0, {}});
            const uint32_t control = channel < 2 ? r.xf((part == 3 ? xf::kAlphaControl : xf::kColorControl) + channel) : 0;
            if (bits(control, 1, 1) || (channel > 1 && channel < 7)) doubtful_ = true;
        }
        if (t.bias == 3 && t.shift != 3) doubtful_ = true;  // compares colours
        const uint32_t chosen = r.bp(bp::kTevSwapAndConstants + unsigned(i) / 2) >> (i & 1 ? 19 : 9) & 31;
        if (chosen < 8) t.constant = chosen ? 256 - 32 * int(chosen) - (chosen < 4 ? 1 : 0) : 255;
        else if (chosen >= 16) {
            const uint32_t which = (chosen - 16) & 3, part = (chosen - 16) >> 2;
            const uint32_t red_alpha = r.tev_constant(2 * which), blue_green = r.tev_constant(2 * which + 1);
            t.constant = int(part == 0 ? bits(red_alpha, 0, 8) : part == 1 ? bits(blue_green, 12, 8) : part == 2 ? bits(blue_green, 0, 8) : bits(red_alpha, 12, 8));
        }
    }
}

namespace {

// Which squares of a row (or of a column) the texels from `first` to `last` lie in, one bit for each.
uint64_t squares(int64_t first, int64_t last, uint32_t how, int64_t size) {
    if (how == 0) first = std::clamp<int64_t>(first, 0, size - 1), last = std::clamp<int64_t>(last, 0, size - 1);
    if (first >= 0 && last < size) return ~0ull >> (63 - last / kSquare) & ~0ull << first / kSquare;
    uint64_t all = 0;
    for (int64_t v = first; v <= last; ++v) all |= 1ull << wrapped(v, how, size) / kSquare;
    return all;
}

}  // namespace

void BoundingBox::find_ranges(Picture& p) {
    p.across = (p.width + kSquare - 1) / kSquare;
    const size_t squares = size_t(p.across) * ((p.height + kSquare - 1) / kSquare);
    p.least.assign(squares, {255, 255, 255, 255}), p.most.assign(squares, {0, 0, 0, 0});
    for (uint32_t y = 0; y < p.height; ++y) {
        for (uint32_t x = 0; x < p.width; ++x) {
            const size_t square = size_t(y / kSquare) * p.across + x / kSquare;
            const uint32_t texel = p.texels[size_t(y) * p.width + x];
            for (uint32_t k = 0; k < 4; ++k) {
                const uint8_t v = uint8_t(texel >> k * 8);
                p.least[square][k] = std::min(p.least[square][k], v), p.most[square][k] = std::max(p.most[square][k], v);
            }
        }
    }
}

// The same question for all pixels of a block, from the smallest and the largest value that each input can have there.
BoundingBox::Answer BoundingBox::block(Shading& s, int px, int py, int w, int h) {
    s.known = false;  // the values are used here
    int varies = -1, least = 0, most = 0;
    for (int n = 0; n < s.input_count; ++n) {
        Shading::Input& input = s.inputs[n];
        // Both a plane and the quotient of two planes are smallest and largest at corners, if the lower one has no zero between them.
        double low[2] = {1e30, 1e30}, high[2] = {-1e30, -1e30};
        int before = 0, behind = 0;
        for (int corner = 0; corner < 4; ++corner) {
            const int x = px + (corner & 1 ? w - 1 : 0), y = py + (corner & 2 ? h - 1 : 0);
            const auto at = [&](int k) { return input.plane[k][0] + input.plane[k][1] * x + input.plane[k][2] * y; };
            const double depth = input.picture ? at(2) : 1;
            before += depth > 1e-9, behind += depth < -1e-9;
            for (int k = 0; k < (input.picture ? 2 : 1); ++k) low[k] = std::min(low[k], at(k) / depth), high[k] = std::max(high[k], at(k) / depth);
        }
        int from = 255, to = 0;
        if (!input.picture) {
            // a little more on both sides, since the pixels between are worked out with other roundings
            from = level(low[0] - 1e-6), to = level(high[0] + 1e-6);
        } else {
            const Picture& p = *input.picture;
            const auto take = [&](size_t square) { from = std::min<int>(from, p.least[square][input.part]), to = std::max<int>(to, p.most[square][input.part]); };
            const bool few = (before == 4 || behind == 4) && high[0] - low[0] < kFewTexels && high[1] - low[1] < kFewTexels && std::abs(low[0]) < 1e6 && std::abs(low[1]) < 1e6;
            if (few) {
                // one texel more on each side for smoothing, and one for rounding
                const auto seen = [&](int n, uint32_t size) { return squares(int64_t(std::floor(low[n])) - 2, int64_t(std::floor(high[n])) + 2, bits(input.filter, 2 * n, 2), size); };
                const uint64_t across = seen(0, p.width);
                for (uint64_t down = seen(1, p.height); down; down &= down - 1)
                    for (uint64_t a = across; a; a &= a - 1) take(size_t(std::countr_zero(down)) * p.across + size_t(std::countr_zero(a)));
            } else {
                for (size_t square = 0; square < p.least.size(); ++square) take(square);
            }
        }
        input.value = from;
        if (from == to) continue;
        if (varies >= 0) return Answer::Mixed;
        varies = n, least = from, most = to;
    }
    if (varies < 0) return passes(s) ? Answer::All : Answer::None;

    bool same = s.varies == varies;
    for (int n = 0; n < s.input_count && same; ++n) same = n == varies || s.others[n] == s.inputs[n].value;
    if (!same) {
        s.varies = varies, s.passing[0] = 0;
        for (int n = 0; n < s.input_count; ++n) s.others[n] = s.inputs[n].value;
        for (int v = 0; v < 256; ++v) s.inputs[varies].value = v, s.passing[v + 1] = uint16_t(s.passing[v] + passes(s));
    }
    const int passing = s.passing[most + 1] - s.passing[least];
    return !passing ? Answer::None : passing == most - least + 1 ? Answer::All : Answer::Mixed;
}

// Does the alpha of the pixel pass the test? Its place is counted from the first pixel of the planes.
bool BoundingBox::passes(Shading& s, int px, int py) {
    bool same = s.known;
    for (Shading::Input& input : std::span(s.inputs, size_t(s.input_count))) {
        const auto at = [&](int n) { return input.plane[n][0] + input.plane[n][1] * px + input.plane[n][2] * py; };
        int value;
        if (!input.picture) {
            value = level(at(0));
        } else {
            const Picture& p = *input.picture;
            const uint32_t how_x = bits(input.filter, 0, 2), how_y = bits(input.filter, 2, 2);
            const auto get = [&](int64_t x, int64_t y) {
                return int(p.texels[size_t(wrapped(y, how_y, p.height)) * p.width + size_t(wrapped(x, how_x, p.width))] >> input.part * 8 & 255);
            };
            const auto steps = [](double v) { return std::abs(v) < 1e9 ? int64_t(v * 128) : 0; };
            const double depth = at(2);
            int64_t x = steps(at(0) / depth), y = steps(at(1) / depth);
            if (bits(input.filter, 4, 1)) {  // smooth
                x -= 64, y -= 64;
                const int64_t fx = x & 127, fy = y & 127, tx = x >> 7, ty = y >> 7;
                value = int((get(tx, ty) * (128 - fx) * (128 - fy) + get(tx + 1, ty) * fx * (128 - fy) + get(tx, ty + 1) * (128 - fx) * fy + get(tx + 1, ty + 1) * fx * fy) >> 14);
            } else {
                value = get(x >> 7, y >> 7);
            }
        }
        same &= value == input.value;
        input.value = value;
    }
    if (same) return s.passed;
    s.known = true;
    return s.passed = passes(s);
}

bool BoundingBox::passes(const Shading& s) {
    int registers[4];
    std::copy(s.start, s.start + 4, registers);
    int last = 0;
    for (int i = 0; i < s.count; ++i) {
        const Shading::Stage& t = s.stages[i];
        const int texel = t.texel < 0 ? 255 : s.inputs[t.texel].value, color = t.color < 0 ? 0 : s.inputs[t.color].value;
        int in[4];
        for (int k = 0; k < 4; ++k) in[k] = t.in[k] < 4 ? registers[t.in[k]] : t.in[k] == 4 ? texel : t.in[k] == 5 ? color : t.in[k] == 6 ? t.constant : 0;
        const int a = in[0] & 255, b = in[1] & 255, c = in[2] & 255;
        int out;
        if (t.bias == 3) {
            out = in[3] + ((t.minus ? a == b : a > b) ? c : 0);
        } else {
            const int share = c + (c >> 7), up = t.shift == 3 ? 0 : t.shift;
            const int mixed = (((a * (256 - share) + b * share) << up) + (t.shift == 3 ? 0 : t.minus ? 127 : 128)) >> 8;
            out = (in[3] + (t.bias == 1 ? 128 : t.bias == 2 ? -128 : 0)) * (1 << up) + (t.minus ? -mixed : mixed);
            if (t.shift == 3) out >>= 1;
        }
        last = registers[t.to] = t.clamp ? std::clamp(out, 0, 255) : std::clamp(out, -1024, 1023);
    }
    last &= 255;
    const bool a = compare(bits(s.test, 16, 3), last, int(bits(s.test, 0, 8))), b = compare(bits(s.test, 19, 3), last, int(bits(s.test, 8, 8)));
    switch (bits(s.test, 22, 2)) {
        case 0: return a && b;
        case 1: return a || b;
        case 2: return a != b;
        default: return a == b;
    }
}

}  // namespace gx
