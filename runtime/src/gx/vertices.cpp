// SPDX-License-Identifier: MPL-2.0
#include "gx/vertices.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

#include "gx/hash.h"

namespace gx {
namespace {

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }
uint32_t be16(const uint8_t* p) { return uint32_t(p[0]) << 8 | p[1]; }
uint32_t be32(const uint8_t* p) { return be16(p) << 16 | be16(p + 2); }

constexpr uint8_t kNumberBytes[8] = {1, 1, 2, 2, 4, 0, 0, 0};
constexpr uint8_t kColorBytes[8] = {2, 3, 4, 2, 3, 4, 0, 0};

template <int Kind>
uint32_t number(const uint8_t* p, float scale) {
    if constexpr (Kind == 4) return be32(p);  // any bits, also those of no number
    float f;
    if constexpr (Kind == 0) f = float(p[0]);
    if constexpr (Kind == 1) f = float(int8_t(p[0]));
    if constexpr (Kind == 2) f = float(be16(p));
    if constexpr (Kind == 3) f = float(int16_t(be16(p)));
    return std::bit_cast<uint32_t>(f * scale);
}

constexpr uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a) { return r | g << 8 | b << 16 | a << 24; }
constexpr uint32_t up4(uint32_t v) { return (v & 15) * 17; }
constexpr uint32_t up5(uint32_t v) { return (v & 31) << 3 | (v & 31) >> 2; }
constexpr uint32_t up6(uint32_t v) { return (v & 63) << 2 | (v & 63) >> 4; }

template <int Kind>
uint32_t color(const uint8_t* p) {
    if constexpr (Kind == 0) {
        const uint32_t v = be16(p);
        return rgba(up5(v >> 11), up6(v >> 5), up5(v), 255);
    } else if constexpr (Kind == 1 || Kind == 2) {
        return rgba(p[0], p[1], p[2], 255);
    } else if constexpr (Kind == 3) {
        const uint32_t v = be16(p);
        return rgba(up4(v >> 12), up4(v >> 8), up4(v >> 4), up4(v));
    } else if constexpr (Kind == 4) {
        const uint32_t v = uint32_t(p[0]) << 16 | be16(p + 1);
        return rgba(up6(v >> 18), up6(v >> 12), up6(v >> 6), up6(v));
    } else {
        return rgba(p[0], p[1], p[2], p[3]);
    }
}

// Where the elements of a part are, one after the other.
struct Direct {
    const uint8_t* in;
    uint32_t step;
    const uint8_t* next() { return std::exchange(in, in + step); }
};
struct Index8 {
    const uint8_t* in;
    uint32_t step;
    const uint8_t* base;  // of index 0; only what decode_vertices has checked is read
    uint32_t stride;
    uint32_t low;
    const uint8_t* next() { return base + size_t(*std::exchange(in, in + step) - low) * stride; }
};
struct Index16 {
    const uint8_t* in;
    uint32_t step;
    const uint8_t* base;
    uint32_t stride;
    uint32_t low;
    const uint8_t* next() { return base + size_t(be16(std::exchange(in, in + step)) - low) * stride; }
};

template <int Kind, int Numbers, int Pad, class From>
void numbers(From from, uint32_t count, uint32_t* out, uint32_t words, float scale) {
    for (; count; --count, out += words) {
        const uint8_t* p = from.next();
        for (int i = 0; i < Numbers; ++i) out[i] = number<Kind>(p + i * kNumberBytes[Kind], scale);
        for (int i = Numbers; i < Pad; ++i) out[i] = 0;
    }
}
template <int Kind, class From>
void numbers(From from, uint32_t count, uint32_t* out, uint32_t words, float scale, int n, bool coord) {
    if (n == 1) numbers<Kind, 1, 2>(from, count, out, words, scale);
    else if (n == 2 && coord) numbers<Kind, 2, 2>(from, count, out, words, scale);
    else if (n == 2) numbers<Kind, 2, 3>(from, count, out, words, scale);
    else if (n == 3) numbers<Kind, 3, 3>(from, count, out, words, scale);
    else numbers<Kind, 9, 9>(from, count, out, words, scale);
}
template <int Kind, class From>
void colors(From from, uint32_t count, uint32_t* out, uint32_t words) {
    for (; count; --count, out += words) *out = color<Kind>(from.next());
}

template <class From>
void read_part(const VertexReader::Part& p, From from, uint32_t count, uint32_t* out, uint32_t words) {
    if (p.array == 2 || p.array == 3) {
        switch (p.kind) {
        case 0: return colors<0>(from, count, out, words);
        case 1: return colors<1>(from, count, out, words);
        case 2: return colors<2>(from, count, out, words);
        case 3: return colors<3>(from, count, out, words);
        case 4: return colors<4>(from, count, out, words);
        default: return colors<5>(from, count, out, words);
        }
    }
    const float scale = 1.0f / float(1u << p.shift);
    const bool coord = p.array >= 4;
    switch (p.kind) {
    case 0: return numbers<0>(from, count, out, words, scale, p.numbers, coord);
    case 1: return numbers<1>(from, count, out, words, scale, p.numbers, coord);
    case 2: return numbers<2>(from, count, out, words, scale, p.numbers, coord);
    case 3: return numbers<3>(from, count, out, words, scale, p.numbers, coord);
    default: return numbers<4>(from, count, out, words, scale, p.numbers, coord);
    }
}

}  // namespace

void VertexReader::set_format(const Registers& r, unsigned format) {
    const uint32_t present = r.cp(cp::kVertexParts0), coords = r.cp(cp::kVertexParts1);
    const uint32_t a = r.cp(cp::kFormatA + format), b = r.cp(cp::kFormatB + format), c = r.cp(cp::kFormatC + format);
    *this = {};
    uint32_t at = 0;
    matrix_bits = present & 0x1FF;
    matrices = uint8_t(std::popcount(uint32_t(matrix_bits)));
    at += matrices;
    if (matrices) layout |= part::kMatrices;
    layout |= part::kPosition;
    // numbers of 8 bits are only moved down if the format says so
    const bool bytes_too = bits(a, 30, 1);
    auto add = [&](uint8_t array, uint32_t how, uint32_t kind, uint32_t count, uint32_t each, uint32_t shift, uint16_t bit, uint8_t skip, uint8_t out) {
        if (!how) return;
        if (!each) error = "the vertex format has a number of unknown kind";
        const uint8_t bytes = uint8_t(each * count);
        parts[part_count++] = {array, uint8_t(how), uint8_t(kind), uint8_t(count), uint8_t(shift), uint8_t(at), out, skip, bytes};
        at += how == 1 ? bytes : how - 1;
        layout |= bit;
        if (how > 1) arrays |= uint16_t(1u << array);
    };
    auto shift = [&](uint32_t kind, uint32_t n) { return kind < 2 && !bytes_too ? 0 : n; };
    const uint32_t position = bits(a, 1, 3), normal = bits(a, 10, 3), normal_how = bits(present, 11, 2);
    if (!bits(present, 9, 2)) error = "the vertices have no position";
    add(0, bits(present, 9, 2), position, bits(a, 0, 1) ? 3 : 2, kNumberBytes[position], shift(position, bits(a, 4, 5)), part::kPosition, 0, 0);
    // normals have a fixed point of their own
    const uint32_t normal_shift = normal < 2 ? 6 : normal < 4 ? 14 : 0;
    if (!bits(a, 9, 1)) {
        add(1, normal_how, normal, 3, kNumberBytes[normal], normal_shift, part::kNormal, 0, 0);
    } else if (normal_how > 1 && bits(a, 31, 1)) {  // an index each for normal, tangent, binormal
        for (uint8_t i = 0; i < 3; ++i) add(1, normal_how, normal, 3, kNumberBytes[normal], normal_shift, part::kNormal | part::kTangents, uint8_t(3 * i * kNumberBytes[normal]), uint8_t(3 * i));
    } else {
        add(1, normal_how, normal, 9, kNumberBytes[normal], normal_shift, part::kNormal | part::kTangents, 0, 0);
    }
    for (uint8_t i = 0; i < 2; ++i) {
        const uint32_t kind = bits(a, 14 + 4 * i, 3);
        add(uint8_t(2 + i), bits(present, 13 + 2 * i, 2), kind, 1, kColorBytes[kind], 0, uint16_t(part::kColor0 << i), 0, 0);
    }
    // texture coordinates: a bit "two numbers", the kind of number, the shift
    const uint32_t coord[8] = {bits(a, 21, 9), bits(b, 0, 9), bits(b, 9, 9), bits(b, 18, 9), bits(b, 27, 4) | bits(c, 0, 5) << 4, bits(c, 5, 9), bits(c, 14, 9), bits(c, 23, 9)};
    for (uint8_t i = 0; i < 8; ++i) {
        const uint32_t kind = bits(coord[i], 1, 3);
        add(uint8_t(4 + i), bits(coords, 2 * i, 2), kind, coord[i] & 1 ? 2 : 1, kNumberBytes[kind], shift(kind, coord[i] >> 4), uint16_t(part::kCoord0 << i), 0, 0);
    }
    in_size = uint8_t(at);
    words = uint8_t(layout_words(layout));
    for (int i = 0; i < part_count; ++i) {
        Part& p = parts[i];
        const uint16_t bit = p.array == 0 ? part::kPosition : p.array == 1 ? part::kNormal : p.array < 4 ? uint16_t(part::kColor0 << (p.array - 2)) : uint16_t(part::kCoord0 << (p.array - 4));
        p.out = uint8_t(p.out + layout_offset(layout, bit));
    }
    // the parts say all that matters of the format
    uint8_t k[sizeof parts + 4];
    const size_t n = sizeof(Part) * part_count;
    std::memcpy(k, parts.data(), n);
    k[n] = uint8_t(matrix_bits);
    k[n + 1] = uint8_t(matrix_bits >> 8);
    format_key = hash64(k, n + 2);
    set_arrays(r);
}

void VertexReader::set_arrays(const Registers& r) {
    uint32_t k[2 + 2 * kArrays] = {uint32_t(format_key), uint32_t(format_key >> 32)};
    uint32_t n = 2;
    for (unsigned i = 0; i < unsigned(kArrays); ++i) {
        if (!(arrays >> i & 1)) continue;
        base[i] = r.cp(cp::kArrayBase + i);
        stride[i] = r.cp(cp::kArrayStride + i) & 0xFF;
        k[n++] = base[i];
        k[n++] = stride[i];
    }
    key = hash64(k, n * sizeof k[0]);
}

int decode_vertices(const VertexReader& r, const Memory& memory, const uint8_t* in, uint32_t count, uint32_t* out,
                    std::array<ArrayUse, kArrays>& used, std::string& why) {
    used = {};
    if (!count) return 0;
    const uint32_t step = r.in_size, words = r.words;

    // vertices to leave out: rare, so the others are copied together and read like a normal draw
    std::vector<uint8_t> kept;
    if (const VertexReader::Part& p = r.parts[0]; p.how > 1) {
        const uint32_t none = p.how == 2 ? 0xFF : 0xFFFF;
        auto index = [&](uint32_t i) { const uint8_t* v = in + size_t(i) * step + p.in; return p.how == 2 ? uint32_t(*v) : be16(v); };
        bool any = false;
        for (uint32_t i = 0; i < count; ++i) any |= index(i) == none;
        if (any) {
            for (uint32_t i = 0; i < count; ++i) {
                if (index(i) != none) kept.insert(kept.end(), in + size_t(i) * step, in + size_t(i + 1) * step);
            }
            in = kept.data();
            count = uint32_t(kept.size() / step);
            if (!count) return 0;
        }
    }

    if (r.matrices) {
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* v = in + size_t(i) * step;
            uint32_t w[2] = {0, 0};
            for (uint32_t b = r.matrix_bits; b; b &= b - 1) {
                const int k = std::countr_zero(b);
                w[k / 5] |= uint32_t(*v++ & 63) << k % 5 * 6;
            }
            out[size_t(i) * words] = w[0];
            out[size_t(i) * words + 1] = w[1];
        }
    }
    for (int i = 0; i < r.part_count; ++i) {
        const VertexReader::Part& p = r.parts[i];
        const uint8_t* at = in + p.in;
        if (p.how == 1) {
            read_part(p, Direct{at, step}, count, out + p.out, words);
            continue;
        }
        uint32_t low = 0xFFFF, high = 0;
        for (uint32_t k = 0; k < count; ++k) {
            const uint8_t* v = at + size_t(k) * step;
            const uint32_t index = p.how == 2 ? *v : be16(v);
            low = std::min(low, index);
            high = std::max(high, index);
        }
        const uint32_t stride = r.stride[p.array];
        const uint32_t from = (r.base[p.array] & 0x3FFFFFFF) + low * stride + p.skip, size = (high - low) * stride + p.bytes;
        const uint8_t* data = memory.at(from, size);
        // the sum can have left the 30 bits of an address
        if (!data || from >> 30) {
            char s[128];
            snprintf(s, sizeof s, "array %u at 0x%08X, entries %u to %u of %u bytes: not in memory", p.array, r.base[p.array], low, high, stride);
            why = s;
            return -1;
        }
        ArrayUse& u = used[p.array];
        const uint32_t end = u.size ? std::max(u.address + u.size, from + size) : from + size;
        u.address = u.size ? std::min(u.address, from) : from;
        u.size = end - u.address;
        if (p.how == 2) read_part(p, Index8{at, step, data, stride, low}, count, out + p.out, words);
        else read_part(p, Index16{at, step, data, stride, low}, count, out + p.out, words);
    }
    return int(count);
}

}  // namespace gx
