// SPDX-License-Identifier: MPL-2.0
// Tests of decoded vertices, their cache and the draw list (runtime/src/gx) with small data made here.
#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <thread>

#include "gx/bounding_box.h"
#include "gx/frame_builder.h"
#include "gx/moves.h"
#include "gx/ring.h"
#include "gx/thread.h"
#include "gx_test.h"

namespace {

gx::Memory view(const Bytes& mem1, const Bytes& mem2 = {}) { return {mem1.data(), uint32_t(mem1.size()), mem2.data(), uint32_t(mem2.size())}; }
void put(Bytes& mem, uint32_t at, const Bytes& b) { std::copy(b.begin(), b.end(), mem.begin() + at); }
uint32_t word(float f) { return std::bit_cast<uint32_t>(f); }

// registers for one kind of vertex
struct Format {
    uint32_t parts = 0, coords = 0, a = 1u << 30, b = 0, c = 0;
    gx::Registers registers() const {
        gx::Registers r;
        r.write_cp(gx::cp::kVertexParts0, parts);
        r.write_cp(gx::cp::kVertexParts1, coords);
        r.write_cp(gx::cp::kFormatA, a);
        r.write_cp(gx::cp::kFormatB, b);
        r.write_cp(gx::cp::kFormatC, c);
        return r;
    }
};

std::vector<uint32_t> decode(const gx::Registers& r, const Bytes& mem, const Bytes& in, uint32_t count, std::string* why = nullptr) {
    gx::VertexReader reader;
    reader.set_format(r, 0);
    CHECK(!reader.error && reader.in_size == r.vertex_size(0));
    CHECK(in.size() == size_t(count) * reader.in_size);
    // exactly as large as they have to be, for the address sanitizer
    const std::unique_ptr<uint8_t[]> exact(new uint8_t[in.size()]);
    std::copy(in.begin(), in.end(), exact.get());
    const std::unique_ptr<uint32_t[]> out(new uint32_t[size_t(count) * reader.words]);
    std::array<gx::ArrayUse, gx::kArrays> used;
    std::string e;
    const int n = gx::decode_vertices(reader, view(mem), exact.get(), count, out.get(), used, e);
    if (why) *why = e;
    CHECK((n < 0) == !e.empty());
    return n < 0 ? std::vector<uint32_t>() : std::vector<uint32_t>(out.get(), out.get() + size_t(n) * reader.words);
}
using Out = std::vector<uint32_t>;

}  // namespace

void test_memory_watch() {
    Bytes a(5000), b(3000);
    gx::MemoryWatch w(view(a, b));
    const auto r = w.range(0x80000000 + 1000, 100), s = w.range(0x90000000 + 2990, 10), end = w.range(5000, 0);
    const uint64_t t0 = std::max({w.changed(r), w.changed(s), w.changed(end)});
    CHECK(t0 > 0 && t0 == w.now());
    const uint64_t hashed = w.bytes_hashed();
    CHECK(hashed == 2 * 1024 + (3000 - 2048) + (5000 - 4096));
    a[1030] = 1;
    CHECK(w.changed(r) <= t0 && w.bytes_hashed() == hashed);  // once per frame
    const uint32_t epoch = w.epoch();
    w.written(0xC0000000 + 1030, 1);
    CHECK(w.epoch() != epoch && w.changed(r) > t0 && w.changed(s) <= t0);
    const uint64_t t1 = w.now();
    b[2999] = 1;
    a[0] = 0;
    w.next_frame();
    CHECK(w.changed(r) <= t1 && w.changed(s) > t1);
    w.written(0x90000000 + 2999, 2);  // not all of it is memory: ignored
    w.written(0xFFFFFFFF, 0xFFFFFFFF);
    w.written(0, 0);
}

void test_vertices() {
    using namespace gx;
    // numbers: one position of three, by kind; seven bits down
    const struct { uint32_t kind; Bytes in; float out[3]; } numbers[] = {
        {0, {0, 128, 255}, {0, 1, 255 / 128.f}},
        {1, {0x80, 0x7F, 0xFF}, {-1, 127 / 128.f, -1 / 128.f}},
        {2, {0x80, 0, 0, 1, 0xFF, 0xFF}, {256, 1 / 128.f, 65535 / 128.f}},
        {3, {0x80, 0, 0, 1, 0xFF, 0xFF}, {-256, 1 / 128.f, -1 / 128.f}},
        {4, {0x3F, 0x80, 0, 0, 0xC0, 0, 0, 0, 0x7F, 0x80, 0, 1}, {1, -2, 0}},
    };
    for (const auto& n : numbers) {
        Format f{.parts = 1 << 9, .a = 1u << 30 | 7 << 4 | n.kind << 1 | 1};
        Out out = decode(f.registers(), {}, n.in, 1), want{word(n.out[0]), word(n.out[1]), word(n.out[2])};
        if (n.kind == 4) want[2] = 0x7F800001;  // passed on as it is
        CHECK(out == want);
        // without the flag, numbers of 8 bits stay whole
        f.a &= ~(1u << 30);
        out = decode(f.registers(), {}, n.in, 1);
        if (n.kind < 2) CHECK(out[1] == word(n.out[1] * 128));
        else CHECK(out == want);
        // two numbers: the third is 0
        f.a &= ~1u;
        out = decode(f.registers(), {}, Bytes(n.in.begin(), n.in.begin() + long(n.in.size() / 3 * 2)), 1);
        CHECK(out.size() == 3 && out[2] == 0);
    }
    // colours: 565, 888, 888x, 4444, 6666, 8888
    const struct { uint32_t kind; Bytes in; uint32_t out; } colors[] = {
        {0, {0x84, 0x10}, 0xFF848284}, {0, {0xF8, 0x1F}, 0xFFFF00FF}, {1, {1, 2, 3}, 0xFF030201}, {2, {1, 2, 3, 4}, 0xFF030201},
        {3, {0x12, 0x34}, 0x44332211}, {4, {0x04, 0x20, 0xC4}, 0x100C0804}, {4, {0xFF, 0xF0, 0x00}, 0x0000FFFF}, {5, {1, 2, 3, 4}, 0x04030201}};
    for (const auto& c : colors) {
        const Format f{.parts = 1 << 9 | 1 << 15, .a = 1u << 30 | c.kind << 18};
        Bytes in(2 + c.in.size());
        std::copy(c.in.begin(), c.in.end(), in.begin() + 2);
        CHECK((decode(f.registers(), {}, in, 1) == Out{0, 0, 0, c.out}));
    }
    // normals have their own fixed point; three of them, by one index and by three
    Bytes mem(0x400);
    for (int i = 0; i < 9; ++i) mem[0x100 + size_t(i)] = uint8_t(8 * i);  // of s8: 1/8 more each
    for (int i = 0; i < 9; ++i) mem[0x120 + size_t(i)] = uint8_t(-8 * i);
    Format f{.parts = 1 << 9 | 2 << 11, .a = 1u << 30 | 1 << 9 | 1 << 10};
    Registers r = f.registers();
    r.write_cp(cp::kArrayBase + 1, 0x80000100);
    r.write_cp(cp::kArrayStride + 1, 0x20);
    Out want{0, 0, 0};
    for (int i = 0; i < 9; ++i) want.push_back(word(float(i) / 8));
    CHECK(decode(r, mem, {0, 0, 0}, 1) == want);
    r.write_cp(cp::kFormatA, f.a | 1u << 31);
    for (size_t i = 6; i < 9; ++i) want[i] = word(-float(i - 3) / 8);
    CHECK(decode(r, mem, {0, 0, 0, 1, 0}, 1) == want);
    // matrix indices: position, coordinates 3, 4 and 7
    f = {.parts = 1 | 1 << 4 | 1 << 5 | 1 << 8 | 1 << 9, .coords = 1 << 14, .c = 1 << 23};
    CHECK((decode(f.registers(), {}, {0xC1, 2, 3, 63, 9, 8, 7, 6}, 1) == Out{1 | 2 << 24, 3 | 63 << 18, word(9), word(8), 0, word(7), word(6)}));
    VertexReader reader;
    reader.set_format(f.registers(), 0);
    CHECK(reader.layout == (part::kMatrices | part::kPosition | part::kCoord0 << 7) && layout_offset(reader.layout, part::kCoord0 << 7) == 5);

    // The same random vertices in the stream and in arrays, all parts at once
    std::mt19937 rng(6);
    for (int round = 0; round < 400; ++round) {
        Format all{.parts = uint32_t(rng() % 512) | 1 << 9 | 1 << 11 | 1 << 13 | 1 << 15, .coords = 0x5555};
        auto kind = [&] { return rng() % 5; };
        all.a = (rng() & 0xC2000200) | (rng() % 2) | kind() << 1 | rng() % 32 << 4 | kind() << 10 | rng() % 6 << 14 | rng() % 6 << 18 | rng() % 2 << 21 | kind() << 22 | rng() % 32 << 25;
        auto coord = [&] { return rng() % 2 | kind() << 1 | rng() % 32 << 4; };
        const uint64_t bc = uint64_t(coord()) | uint64_t(coord()) << 9 | uint64_t(coord()) << 18;
        const uint32_t c4 = coord();
        all.b = uint32_t(bc) | (c4 & 15) << 27;
        all.c = c4 >> 4 | coord() << 5 | coord() << 14 | coord() << 23;
        const Registers direct = all.registers();
        reader.set_format(direct, 0);
        const uint32_t count = 1 + rng() % 9;
        Bytes in(size_t(count) * reader.in_size);
        for (uint8_t& b : in) b = uint8_t(rng());
        const Out expected = decode(direct, {}, in, count);

        // element k of the vertex goes to entry `order[k]` of its array
        Bytes memory(0x20000);
        const bool wide = rng() % 2;
        Format indexed = all;
        indexed.parts = (all.parts & 0x1FF) | (wide ? 3 : 2) * (1 << 9 | 1 << 11 | 1 << 13 | 1 << 15);
        indexed.coords = (wide ? 3 : 2) * 0x5555;
        Registers ri = indexed.registers();
        std::vector<uint32_t> order(count);
        for (uint32_t i = 0; i < count; ++i) order[i] = i * 7 % 60 + rng() % 7;
        Bytes list;
        const bool three = all.a >> 9 & 1 && all.a >> 31;
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* v = in.data() + size_t(i) * reader.in_size;
            list.insert(list.end(), v, v + reader.matrices);
            for (int p = 0; p < reader.part_count; ++p) {
                const VertexReader::Part& part = reader.parts[size_t(p)];
                const uint32_t base = 0x2000u * part.array, stride = 64;
                std::copy_n(v + part.in, part.bytes, memory.begin() + base + order[i] * stride);
                ri.write_cp(uint8_t(cp::kArrayBase + part.array), 0x80000000 + base);
                ri.write_cp(uint8_t(cp::kArrayStride + part.array), stride);
                for (int k = 0; k < (part.array == 1 && three ? 3 : 1); ++k) {
                    if (wide) list.push_back(0);
                    list.push_back(uint8_t(order[i]));
                }
            }
        }
        CHECK(decode(ri, memory, list, count) == expected);
    }

    // a position with the highest index is no vertex; other parts may have it
    f = {.parts = 2 << 9 | 1 << 13, .a = 1u << 30 | 5 << 14};
    r = f.registers();
    r.write_cp(cp::kArrayStride, 1);
    mem.assign(0x101, 5);
    CHECK((decode(r, mem, {0xFF, 1, 1, 1, 1, 0, 2, 2, 2, 2, 0xFF, 3, 3, 3, 3}, 3) == Out{word(5), word(5), 0, 0x02020202}));
    CHECK(decode(r, mem, {0xFF, 1, 1, 1, 1}, 1).empty());
    // the end of an array and of the memory
    std::string why;
    CHECK(decode(r, mem, {0xFE, 1, 1, 1, 1}, 1).size() == 4);
    r.write_cp(cp::kArrayBase, 1);
    decode(r, mem, {0xFE, 1, 1, 1, 1}, 1, &why);
    CHECK(why.empty());
    for (uint32_t base : {2u, 0x101u, 0x10000000u, 0xBFFFFFFFu, 0xFFFFFFFFu}) {
        r.write_cp(cp::kArrayBase, base);
        decode(r, mem, {0xFE, 1, 1, 1, 1}, 1, &why);
        CHECK(why.find("not in memory") != std::string::npos);
    }
    f.a |= 6 << 1;  // unknown, but only an index in the stream
    reader.set_format(f.registers(), 0);
    CHECK(reader.error);
}

void test_vertex_cache() {
    using namespace gx;
    Bytes mem(0x8000);
    MemoryWatch watch(view(mem));
    VertexCache cache(watch);
    Registers r = Format{.parts = 2 << 9}.registers();
    r.write_cp(cp::kArrayBase, 0x4000);
    r.write_cp(cp::kArrayStride, 2);
    VertexReader reader;
    auto now = [&] { reader.set_format(r, 0); };
    now();
    for (uint32_t i = 0; i < 0x100; ++i) mem[0x4000 + i] = uint8_t(i);
    put(mem, 0x103, {1, 2, 3});
    put(mem, 0x203, {4, 5, 6});
    std::vector<Words> fresh;
    std::string why;
    auto find = [&](uint32_t address, uint32_t offset = 0) {
        const List list{address, 32, mem.data() + (address & 0xFFFF)};
        return cache.find(reader, {Primitive::Triangles, 0, 3, 1, list.data + offset + 3, &list, offset}, fresh, why);
    };
    auto x = [&](const VertexCache::Vertices& v, int i) { return std::bit_cast<float>(cache.words()[v.first_word + 3 * size_t(i)]); };

    const auto a = find(0x80000100), b = find(0x80000200);
    CHECK(a.count == 3 && x(a, 0) == 2 && x(b, 2) == 12 && fresh.size() == 2 && fresh[1].first == b.first_word && fresh[1].count == 9);
    CHECK(a.use == 0 && find(0x80000100).use == 1 && find(0x00000100).use == 2 && find(0x800000F0, 0x10).use == 3);
    CHECK(cache.stats().added == 2 && cache.stats().hits == 3 && fresh.size() == 2);
    auto frame = [&] {
        cache.next_frame();
        watch.next_frame();
        fresh.clear();
    };
    frame();
    CHECK(find(0x80000100).use == 0 && find(0x80000200).first_word == b.first_word && fresh.empty());
    // the other half of the block changes
    mem[0x40F0] = 99;
    frame();
    CHECK(find(0x80000100).first_word == a.first_word && cache.stats().looked_again == 1 && fresh.empty());
    // a vertex changes: noticed in the next frame, or at once if the game says so
    mem[0x4002] = 50;
    CHECK(x(find(0x80000100), 0) == 2);
    watch.written(0x80004000, 32);
    const auto c = find(0x80000100);
    CHECK(x(c, 0) == 50 && c.first_word != a.first_word && fresh.size() == 1 && cache.stats().changed == 1);
    CHECK(x(a, 0) == 2);  // an unfinished picture may need the old ones
    frame();
    mem[0x103] = 7;
    CHECK(x(find(0x80000100), 0) == 14);
    // another array, stride or format is another entry, and the first one is still there
    const uint64_t added = cache.stats().added;
    r.write_cp(cp::kArrayStride, 3);
    now();
    CHECK(x(find(0x80000100), 0) == 21);
    r.write_cp(cp::kArrayStride, 2);
    r.write_cp(cp::kArrayBase, 0x4001);
    now();
    CHECK(x(find(0x80000100), 0) == 15);
    r.write_cp(cp::kArrayBase + 1, 77);  // not used
    now();
    find(0x80000100);
    r.write_cp(cp::kArrayBase, 0x4000);
    r.write_cp(cp::kFormatA, 1u << 30 | 1 << 4);
    now();
    CHECK(x(find(0x80000100), 0) == 7);
    CHECK(cache.stats().added == added + 3);
    // an array that leaves the memory
    r.write_cp(cp::kArrayBase, 0x7FFF);
    now();
    CHECK(find(0x80000100).count < 0 && !why.empty());
    r.write_cp(cp::kArrayBase, 0x4000);
    now();
    CHECK(find(0x80000100).count == 3);
    // old ones go, and their place is used again after some frames
    find(0x80000200);
    const size_t before = cache.words().size();
    for (int i = 0; i < 500; ++i) {
        frame();
        find(0x80000200);
    }
    CHECK(cache.size() == 1);
    for (uint32_t i = 0; i < 4; ++i) find(0x80001000 + 32 * i);
    CHECK(cache.words().size() == before);

    // many draws and changes against a decoder without memory
    std::mt19937 rng(7);
    for (int round = 0; round < 3000; ++round) {
        if (rng() % 8 == 0) frame();
        if (rng() % 4 == 0) {
            const uint32_t at = rng() % 2 ? 0x4000 + rng() % 0x200 : rng() % 0x800;
            mem[at] = uint8_t(rng() % 255);
            watch.written(at, 1);
        }
        r.write_cp(cp::kArrayStride, rng() % 3);
        now();
        const uint32_t address = 0x80000000 + rng() % 64 * 32;
        const auto v = find(address);
        std::vector<uint32_t> plain(9);
        std::array<ArrayUse, kArrays> used;
        const int n = decode_vertices(reader, view(mem), mem.data() + (address & 0xFFFF) + 3, 3, plain.data(), used, why);
        CHECK(n == v.count && !std::memcmp(plain.data(), cache.words().data() + v.first_word, size_t(n) * 12));
    }
}

namespace {

struct Built {
    std::vector<gx::Frame> frames;
    gx::Frame rest;
    std::vector<gx::Pipeline> pipelines;
    std::vector<uint32_t> cached;
    std::string error;
};
Built build(const Bytes& mem, const Bytes& stream, uint32_t largest_index = 0xFFFFFFFF) {
    Built b;
    gx::FrameBuilder f(view(mem), [&](gx::Frame& x) { b.frames.push_back(x); });
    f.set_largest_index(largest_index);
    gx::Parser p(view(mem), f);
    p.feed(stream.data(), stream.size());
    b.error = p.error();
    b.rest = f.frame();
    b.pipelines = f.pipelines();
    b.cached = f.vertex_cache().words();
    return b;
}

// every number in a frame points at something that is there
void check_frame(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached) {
    using gx::Object;
    CHECK(f.objects.size() == f.identities.size());
    size_t index = 0, object = 0;
    for (const gx::DrawCall& d : f.draws) {
        CHECK(d.first_index == index && d.first_object == object && d.index_count && d.object_count && d.object_count <= 0x10000);
        CHECK(d.pipeline < pipelines.size() && d.textures < f.textures.size() && d.view < f.views.size() && d.state < f.states.size());
        index += d.index_count;
        object += d.object_count;
        CHECK(index <= f.indices.size() && object <= f.objects.size());
        const gx::Pipeline& p = pipelines[d.pipeline];
        const uint32_t words = gx::layout_words(p.layout);
        for (uint32_t i = 0; i < d.index_count; ++i) {
            const uint32_t x = f.indices[d.first_index + i];
            CHECK(x >> 16 < d.object_count && (x & 0xFFFF) < f.identities[d.first_object + (x >> 16)].vertices);
        }
        for (uint32_t i = 0; i < d.object_count; ++i) {
            const Object& o = f.objects[d.first_object + i];
            const size_t end = size_t(o.vertices) + size_t(f.identities[d.first_object + i].vertices) * words;
            CHECK(end <= (d.vertices_in_frame ? f.vertices.size() : cached.size()));
            CHECK(size_t(o.position) + 3 <= f.rows.size());
            CHECK(o.normal == Object::kNone || size_t(o.normal) + 3 <= f.rows.size());
            const gx::State& s = f.states[d.state];
            for (int k = 0; k < 8; ++k) {
                CHECK(s.coord_rows[k] == Object::kNone || size_t(s.coord_rows[k]) + 2 <= f.rows.size());
                CHECK(s.second_rows[k] == Object::kNone || size_t(s.second_rows[k]) + 3 <= f.rows.size());
            }
            CHECK((s.fog == Object::kNone) == !p.fog && (s.fog == Object::kNone || s.fog < f.fogs.size()));
            CHECK(s.lights == Object::kNone || s.lights < f.lights.size());
            CHECK((s.indirect == Object::kNone) == !p.indirect_stages && (s.indirect == Object::kNone || s.indirect < f.indirects.size()));
        }
        // the other way to give vertices to a shader
        std::vector<uint32_t> v, x;
        gx::copy_vertices(f, d, p.layout, cached, v, x);
        CHECK(x.size() == d.index_count);
        for (uint32_t i = 0; i < d.index_count; ++i) {
            const uint32_t k = f.indices[d.first_index + i];
            const Object& o = f.objects[d.first_object + (k >> 16)];
            const uint32_t* a = (d.vertices_in_frame ? f.vertices.data() : cached.data()) + o.vertices + size_t(k & 0xFFFF) * words;
            const uint32_t* c = &v[size_t(x[i]) * (words + 1)];
            CHECK(c[0] == k >> 16 && std::equal(a, a + words, c + 1));
        }
    }
    CHECK(index == f.indices.size() && object == f.objects.size());
}

constexpr uint32_t kPositions = 1 << 9, kBytes3 = 1 | 1u << 30;  // three numbers of 8 bits
Stream start() { return Stream().cp(gx::cp::kVertexParts0, kPositions).cp(gx::cp::kFormatA, kBytes3); }

}  // namespace

void test_frames() {
    using namespace gx;
    // indices of each primitive, for 0 to 9 vertices
    const std::map<int, std::map<int, Out>> expected = {
        {0, {{3, {0, 1, 2}}, {4, {0, 1, 2, 0, 2, 3}}, {5, {0, 1, 2, 0, 2, 3}}, {7, {0, 1, 2, 0, 2, 3, 4, 5, 6}}}},
        {2, {{3, {0, 1, 2}}, {5, {0, 1, 2}}, {6, {0, 1, 2, 3, 4, 5}}}},
        {3, {{3, {0, 1, 2}}, {5, {0, 1, 2, 2, 1, 3, 2, 3, 4}}}},
        {4, {{3, {0, 1, 2}}, {5, {0, 1, 2, 0, 2, 3, 0, 3, 4}}}},
        {5, {{2, {0, 1}}, {3, {0, 1}}, {4, {0, 1, 2, 3}}}},
        {6, {{2, {0, 1}}, {4, {0, 1, 1, 2, 2, 3}}}},
        {7, {{1, {0}}, {3, {0, 1, 2}}}}};
    for (const auto& [primitive, counts] : expected) {
        for (const auto& [n, want] : counts) {
            const Built b = build({}, start().draw(uint8_t(0x80 | primitive << 3), uint32_t(n), uint32_t(n) * 3));
            CHECK(b.error.empty() && b.rest.indices == want && b.rest.triangles == (primitive < 5 ? want.size() / 3 : 0));
            CHECK(b.pipelines[b.rest.draws[0].pipeline].topology == (primitive < 5 ? Topology::Triangles : primitive < 7 ? Topology::Lines : Topology::Points));
            check_frame(b.rest, b.pipelines, b.cached);
        }
    }
    for (int primitive = 0; primitive < 8; ++primitive) {  // too few for anything
        const Built b = build({}, start().draw(uint8_t(0x80 | primitive << 3), primitive < 5 ? 2 : primitive < 7 ? 1 : 0, primitive < 5 ? 6 : primitive < 7 ? 3 : 0));
        CHECK(b.error.empty() && b.rest.draws.empty() && b.rest.objects.empty());
    }

    // what joins and what does not
    const auto tri = [](Stream& s) { s.draw(0x90, 3, 9); };
    auto calls = [&](const Stream& between, size_t want) {
        Stream s = start().xf(xf::kTexGenCount, {1}).xf(xf::kMatrixIndex0, {20 << 6}).bp(bp::kTevOrder, 0x40).bp(bp::kTevColorIn, 8).bp(bp::kFog, 1).bp(bp::kFog + 3, 0x200000);
        tri(s);
        s.insert(s.end(), between.begin(), between.end());
        tri(s);
        const Built b = build(Bytes(0x4000), s);
        CHECK(b.error.empty() && b.rest.draws.size() == want && b.rest.objects.size() == 2);
        CHECK(b.rest.indices[3] == (want == 1 ? 0x10000u : 0u));
        check_frame(b.rest, b.pipelines, b.cached);
        return b;
    };
    calls({}, 1);
    Built b = calls(Stream().xf(4, {1, 2, 3}), 1);  // another position matrix
    CHECK(b.rest.objects[0].position != b.rest.objects[1].position);
    CHECK((b.rest.rows[b.rest.objects[1].position + 1] == Row{1, 2, 3, 0}));
    b = calls(Stream().xf(40, {9}), 1);  // a matrix that is not used
    CHECK(b.rest.objects[0].position == b.rest.objects[1].position && b.rest.states.size() == 1);
    b = calls(Stream().bp(0xE0, 5).bp(0xF2, 7).bp(0xF3, 0x0012), 2);  // colour, fog, reference value: numbers of a draw call
    CHECK(b.rest.states.size() == 2 && b.rest.fogs.size() == 2);
    const State& last = b.rest.states[b.rest.draws.back().state];
    CHECK(last.tev_colors[0] == 5 && last.alpha == 0x12 && last.fog == 1 && b.rest.fogs[1].color == 7);
    b = calls(Stream().xf(xf::kMatrixIndex0, {3 | 6 << 6}).xf(24, {1, 2, 3, 4, 5, 6, 7, 8}), 2);  // matrix of the coordinate
    CHECK((b.rest.rows[b.rest.states[b.rest.draws.back().state].coord_rows[0] + 1] == Row{5, 6, 7, 8}));
    b = calls(Stream().bp(0x94, 0x100), 2);                                     // texture 0
    CHECK(b.rest.new_textures.size() == 2 && b.rest.textures[1].slot[0].texture == 1 && b.rest.textures[1].slot[0].address == 0x2000);
    calls(Stream().bp(0x95, 0x100), 1);                                         // texture 1 is not used
    calls(Stream().bp(bp::kBlendMode, 1), 2);
    calls(Stream().bp(bp::kDepthMode, 0x10), 1);                                // no test, so no writing either
    calls(Stream().bp(bp::kAlphaTest, 0x100000), 2);
    calls(Stream().bp(0xC2, 1), 1);                                             // a stage that is not used
    calls(Stream().bp(bp::kGenMode, 1 << 10), 2);
    calls(Stream().xf(xf::kViewport, {1}), 2);
    calls(Stream().bp(bp::kScissorTopLeft, 1), 2);
    calls(Stream().bp(bp::kCopy, 0), 2);
    calls(Stream().bp(bp::kToken, 0), 1);
    calls(Stream().bp(bp::kFog + 3, 0x300000), 2);                              // the other projection
    // no kind of fog: its projection does not count
    b = calls(Stream().bp(bp::kFog + 3, 0x100000), 2);
    CHECK(b.pipelines[b.rest.draws[1].pipeline].fog == 0 && b.rest.states[b.rest.draws.back().state].fog == Object::kNone);
    // without indirect textures a stage still wraps its coordinate and adds the one before; the rest does not count
    b = calls(Stream().bp(bp::kIndirectStage, 0x1FFFFF), 2);
    CHECK(b.pipelines[b.rest.draws[1].pipeline].indirect[0] == 0x1FE000);
    calls(Stream().bp(bp::kIndirectStage, 0x1FFF), 1);
    calls(Stream().cp(cp::kFormatA + 1, 5), 1);
    {
        // another number format with the same parts joins: the shader does not see it
        Stream s = start();
        tri(s);
        s.cp(cp::kFormatA, 1 | 3 << 1 | 1u << 30).draw(0x90, 3, 18);
        CHECK(build({}, s).rest.draws.size() == 1);
        s.cp(cp::kVertexParts0, kPositions | 1 << 13).draw(0x90, 3, 24);
        CHECK(build({}, s).rest.draws.size() == 2);
        s.draw(0xA8, 2, 16);  // lines
        CHECK(build({}, s).rest.draws.size() == 3);
    }

    // settings without an effect do not make another pipeline
    auto pipelines = [&](const Stream& first, const Stream& second) {
        Stream s = start().xf(xf::kTexGenCount, {1}).bp(bp::kTevOrder, 0x40).bp(bp::kTevColorIn, 8);
        s.insert(s.end(), first.begin(), first.end());
        tri(s);
        s.insert(s.end(), second.begin(), second.end());
        tri(s);
        const Built b = build(Bytes(0x4000), s);
        CHECK(b.error.empty());
        check_frame(b.rest, b.pipelines, b.cached);
        return b.pipelines.size();
    };
    auto alpha = [](uint32_t how) { return Stream().bp(bp::kAlphaTest, how << 16); };
    CHECK(pipelines(alpha(7 | 7 << 3), alpha(7 | 1 << 6)) == 1);              // always and always, always or never
    CHECK(pipelines(alpha(7 | 7 << 3), alpha(7 | 2 << 6)) == 1);              // always, exclusive or never
    CHECK(pipelines(alpha(7 | 7 << 3), alpha(7)) == 2);                       // always and never
    CHECK(pipelines(alpha(7 | 7 << 3), alpha(3 << 6)) == 1);                  // never like never
    CHECK(pipelines(alpha(7 | 7 << 3), Stream().bp(bp::kPixelFormat, 0x40)) == 1);  // the depth test first, but nothing vanishes
    CHECK(pipelines(Stream().bp(bp::kDepthMode, 0x17), Stream().bp(bp::kPixelFormat, 0x40)) == 2);
    CHECK(pipelines({}, Stream().bp(bp::kTevSwapAndConstants, 0x1F << 4)) == 1);    // a constant that no stage takes
    CHECK(pipelines(Stream().bp(bp::kTevColorIn, 14), Stream().bp(bp::kTevSwapAndConstants, 0x1F << 4)) == 2);
    CHECK(pipelines(Stream().bp(bp::kTevColorIn, 0x01F8), Stream().bp(bp::kTevColorIn, 0x02F8)) == 1);  // a share of 0 of b
    CHECK(pipelines(Stream().bp(bp::kTevColorIn, 0x301F8), Stream().bp(bp::kTevColorIn, 0x302F8)) == 2);  // but a comparison looks at it
    CHECK(pipelines({}, Stream().bp(bp::kTevColorIn, 0)) == 2);                      // without the texture there is no coordinate
    CHECK(pipelines({}, Stream().bp(bp::kFog + 3, 0x800000)) == 1);                  // fog from nothing to nothing
    CHECK(pipelines({}, Stream().bp(bp::kFog + 3, 0xC00000)) == 2);                  // the backwards kind is not 0 there
    CHECK(pipelines({}, Stream().bp(bp::kDestinationAlpha, 0x100)) == 1);            // the picture has no alpha
    const Stream one = Stream().xf(xf::kPostMatrices, {0x3F800000, 0, 0, 0, 0, 0x3F800000, 0, 0, 0, 0, 0x3F800000, 0}).xf(xf::kPostTexGen, {0});
    CHECK(pipelines(one, Stream().xf(xf::kPostTransform, {1})) == 1);                // a second matrix that changes nothing
    CHECK(pipelines(one, Stream().xf(xf::kPostTransform, {1}).xf(xf::kPostMatrices + 3, {0x3F800000})) == 2);
    CHECK(pipelines(one, Stream().xf(xf::kPostTransform, {1}).xf(xf::kPostTexGen, {0x100})) == 2);

    // frames, copies, lists; the same list twice, and with vertices that name their matrix
    Bytes mem(0x1000);
    Stream list;
    list.draw(0x90, 3, 9).draw(0x98, 4, 12);
    while (list.size() % 32) list.u8(0);
    put(mem, 0x100, list);
    Stream s = start().call(0x80000100, uint32_t(list.size()));
    tri(s);
    s.call(0x80000100, uint32_t(list.size())).bp(bp::kCopyAddress, 0x1234).bp(bp::kBlendMode, 8).bp(bp::kDepthMode, 0x10).bp(bp::kCopy, 0x800);
    s.cp(cp::kVertexParts0, kPositions | 1 | 1 << 1).xf(63 * 4, {1, 2, 3, 4}).xf(xf::kTexGenCount, {1}).bp(bp::kTevOrder, 0x40).bp(bp::kTevColorIn, 8).draw(0x90, 3, 15);
    s.bp(bp::kCopy, 0x4000).draw(0x90, 3, 15);
    b = build(mem, s);
    CHECK(b.error.empty() && b.frames.size() == 1 && b.rest.draws.size() == 1);
    const Frame& f = b.frames[0];
    check_frame(f, b.pipelines, b.cached);
    CHECK(f.objects.size() == 6 && f.draws.size() == 4 && f.copies.size() == 2 && f.triangles == 8 && f.new_vertices.size() == 2);
    // a draw call has cached vertices only, or only those that came in the stream
    CHECK(!f.draws[0].vertices_in_frame && f.draws[0].object_count == 2 && f.draws[1].vertices_in_frame && !f.draws[2].vertices_in_frame && f.draws[3].vertices_in_frame);
    CHECK(f.copies[0].draws == 3 && f.copies[0].address == 0x1234 && !f.copies[0].to_display() && f.copies[1].to_display() && f.copies[1].draws == 4);
    CHECK(f.copies[0].blend_mode == 8 && f.copies[0].depth_mode == 0x10);
    CHECK(f.objects[0].vertices == f.objects[3].vertices && f.identities[3].use == 1 && f.identities[4].place == 12 && f.identities[4].list == 0x80000100);
    CHECK(f.identities[2].list == 0 && f.identities[2].place == 2 && f.identities[2].vertices == 3);
    const uint32_t all = f.objects[5].position;
    CHECK(f.rows.size() - all == 66 && (f.rows[all + 63] == Row{1, 2, 3, 4}) && f.states[f.draws[3].state].coord_rows[0] == all);

    // light: normal matrices only then, and the lights
    s = start().bp(bp::kTevColorIn, 10).xf(xf::kNormalMatrices + 9, {1, 2, 3, 4, 5, 6, 7, 8, 9}).xf(xf::kMatrixIndex0, {3}).xf(xf::kLights + 16, {42});
    tri(s);
    s.xf(xf::kColorCount, {1}).xf(xf::kColorControl, {2});
    tri(s);
    b = build({}, s);
    check_frame(b.rest, b.pipelines, b.cached);
    CHECK(b.rest.objects[0].normal == Object::kNone && (b.rest.rows[b.rest.objects[1].normal + 2] == Row{7, 8, 9, 0}));
    CHECK(b.rest.lights.size() == 1 && b.rest.lights[0].words[1][0] == 42 && b.rest.draws.size() == 2);

    // more objects than an index can count
    s = start();
    for (int i = 0; i < 0x10001; ++i) tri(s);
    b = build({}, s);
    check_frame(b.rest, b.pipelines, b.cached);
    CHECK(b.rest.draws.size() == 2 && b.rest.draws[0].object_count == 0x10000 && b.rest.indices.back() == 2);

    // errors name the place
    b = build(mem, start().cp(cp::kVertexParts0, 2 << 9).cp(cp::kArrayBase, 0x2000).draw(0x90, 3, 3));
    CHECK(b.error.find("not in memory") != std::string::npos && b.error.find("of the stream") != std::string::npos);
    b = build(mem, start().cp(cp::kVertexParts0, 2 << 9).cp(cp::kFormatA, 7 << 1).draw(0x90, 3, 3));
    CHECK(b.error.find("unknown kind") != std::string::npos);
    CHECK(build(mem, start().cp(cp::kVertexParts0, 0).draw(0x90, 3, 0)).error.find("no position") != std::string::npos);

    // many objects of one kind are one draw call, and as few as the device's indices allow
    Stream many = start();
    for (int i = 0; i < 600; ++i) many.draw(0x90, 3, 9);
    b = build(mem, many);
    check_frame(b.rest, b.pipelines, b.cached);
    CHECK(b.error.empty() && b.rest.draws.size() == 1 && b.rest.draws[0].object_count == 600);
    b = build(mem, many, 0xFFFFFF);
    check_frame(b.rest, b.pipelines, b.cached);
    CHECK(b.rest.draws.size() == 3 && b.rest.draws[2].object_count == 88 && std::ranges::max(b.rest.indices) <= 0xFFFFFF);
}

// A list beside the picture is not drawn, unless "Expand" could show it.
void test_lists_beside_the_picture() {
    using namespace gx;
    Bytes mem(0x1000);
    Stream list;
    list.draw(0x90, 3, 9);
    while (list.size() % 32) list.u8(0);
    put(mem, 0x100, list);
    const auto drawn = [&](float x, float y, float z, bool flat) {
        const auto words = [](std::vector<float> v) {
            std::vector<uint32_t> w;
            for (float f : v) w.push_back(std::bit_cast<uint32_t>(f));
            return w;
        };
        const float s = 0.0001f;  // the corners are less than 0.03 from the middle
        Stream t = start().xf(xf::kMatrices, words({s, 0, 0, x, 0, s, 0, y, 0, 0, s, z})).xf(xf::kProjection, words({1, 0, 1, 0, -0.01f, -0.5f})).xf(xf::kProjection + 6, {uint32_t(flat)});
        const Built b = build(mem, t.call(0x80000100, uint32_t(list.size())));
        CHECK(b.error.empty() && b.rest.draws.size() == b.rest.objects.size());
        return b.rest.objects.size() == 1;
    };
    for (const auto& [place, seen] : std::map<float, bool>{{0, true}, {1.3f, true}, {1.45f, true}, {1.6f, false}, {-1.3f, true}, {-1.6f, false}}) {
        CHECK(drawn(place, 0, -10, true) == seen && drawn(0, place, -10, true) == seen);
        CHECK(drawn(10 * place, 0, -10, false) == seen && drawn(0, 10 * place, -10, false) == seen);
    }
    CHECK(!drawn(0, 0, 10, false));  // behind the eye
}

void test_frames_from_ring() {
    // The game changes a list and a texture as soon as the commands that use them were carried out.
    using namespace gx;
    Bytes mem(0x4000);
    std::vector<uint32_t> seen;
    FrameBuilder f(view(mem), [&](Frame& x) {
        CHECK(x.draws.size() == 1 && x.new_vertices.size() == 1 && x.new_textures.size() == 1);
        seen.push_back(x.texels[0]);
        seen.push_back(f.vertex_cache().words()[x.objects[0].vertices]);
    });
    Parser p(view(mem), f);
    Ring ring;
    std::thread t([&] { ring.run(p); });
    const Stream once = start().bp(bp::kTevOrder, 0x40).bp(bp::kTevColorIn, 8).bp(0x88, 7 | 3 << 10 | 1 << 20).bp(0x94, 0x100);
    ring.write(once.data(), once.size());
    const Stream list = Stream().draw(0x90, 3, 9), frame = Stream().call(0x80000100, uint32_t(list.size())).bp(bp::kCopy, 0x4000);
    for (uint32_t i = 0; i < 500; ++i) {
        put(mem, 0x100, list);
        mem[0x103] = uint8_t(i);
        mem[0x2000] = uint8_t(i + 1);
        ring.write(frame.data(), frame.size());
        CHECK(ring.wait(ring.position()) == Ring::Wait::Done);
    }
    ring.finish();
    t.join();
    CHECK(!ring.stopped() && seen.size() == 1000);
    for (uint32_t i = 0; i < 500; ++i) CHECK(seen[2 * i] == ((i + 1) & 0xFF) * 0x01010101 && seen[2 * i + 1] == word(float(i & 0xFF)));
}

void test_written_memory() {
    using namespace gx;
    {
        Bytes mem(0x1000, 1);
        Flushed f;
        Memory m = view(mem);
        m.flushed = &f;
        CHECK(m.at(0x100, 4) == mem.data() + 0x100);
        f.add(0x80000100, Bytes(0x40, 2));
        f.add(0x120, Bytes(0x40, 3));  // the newer one counts in both
        CHECK(m.at(0xC0000100, 0x40)[0x1F] == 2 && m.at(0x100, 0x40)[0x20] == 3 && m.at(0x120, 0x40)[0x3F] == 3);
        CHECK(m.at(0x100, 0x60) == mem.data() + 0x100 && m.at(0xFF, 2) == mem.data() + 0xFF);
        Bytes over(0x80, 1);
        f.lay_over(0xF0, 0x80, over.data());
        CHECK(over[0x0F] == 1 && over[0x10] == 2 && over[0x30] == 3 && over[0x6F] == 3 && over[0x70] == 1);
        // the watch sees what counts, and that it is over
        MemoryWatch w(m);
        const auto r = w.range(0x100, 0x40);
        const uint64_t before = w.changed(r);
        w.next_frame();
        CHECK(w.changed(r) == before);
        f.clear();
        w.next_frame();
        CHECK(w.changed(r) > before && m.at(0x100, 0x40) == mem.data() + 0x100);
        f.add(0x100, Bytes(0x40, 2));
        f.drop(0x13F, 1);
        CHECK(m.at(0x100, 0x40) == mem.data() + 0x100);
    }
    // The game changes its vertices for the next picture as soon as it has sent the commands, and only then waits. What
    // it wrote out of the cache before them counts, however late the graphics thread is.
    Bytes mem(0x4000);
    std::vector<uint32_t> seen;
    std::mt19937 random(1);
    uint32_t reports = 0;
    GraphicsThread::Host host;
    host.draw = [&](const Frame& x, const FrameBuilder& b) {
        CHECK(x.objects.size() == 2 && x.draws.size() == 2);
        CHECK(x.copies.size() == 2 && x.copies[0].scene && x.copies[0].draws == 2 && !x.copies[1].scene);
        seen.push_back(x.vertices[0]);
        seen.push_back(b.vertex_cache().words()[x.objects[1].vertices]);
    };
    host.signal = [&](uint8_t, uint32_t, const BoundingBox::Box&) { ++reports; };
    host.delay = [&] { std::this_thread::sleep_for(std::chrono::microseconds(random() % 300)); };
    GraphicsThread g(view(mem), std::move(host));
    std::thread t([&] { CHECK(g.run()); });
    const Bytes indices = {0x90, 0, 3, 0, 1, 2};
    put(mem, 0x200, indices);
    Stream first = Stream().cp(cp::kVertexParts0, 2 << 9).cp(cp::kFormatA, kBytes3).cp(cp::kArrayBase, 0x100).cp(cp::kArrayStride, 3);
    g.commands(first.data(), first.size());
    Stream draws, end;
    draws.insert(draws.end(), indices.begin(), indices.end());
    draws.call(0x80000200, uint32_t(indices.size()));
    draws.push_back(kSceneDrawn);
    end.bp(bp::kCopy, 0x4000).bp(bp::kDrawDone, 2);
    // a picture between two steps: of another place, and the next one finds the registers as they were
    std::fill_n(mem.begin() + 0x180, 9, uint8_t(77));
    Stream aside;
    aside.u8(kAside).cp(cp::kArrayBase, 0x180);
    aside.insert(aside.end(), draws.begin(), draws.end());
    aside.insert(aside.end(), end.begin(), end.end());
    aside.u8(kAsideOver);
    for (uint32_t i = 0; i < 300; ++i) {
        std::fill_n(mem.begin() + 0x100, 9, uint8_t(i));
        g.memory_written(0x80000100, 9);
        g.commands(draws.data(), draws.size());
        std::fill_n(mem.begin() + 0x100, 9, uint8_t(i + 1));
        g.commands(end.data(), end.size());
        g.wait_for_signals();
        CHECK(reports == 2 * i + 1);
        g.commands(aside.data(), aside.size());
        g.wait_for_signals();
        CHECK(reports == 2 * i + 2);
        // what the pipe held when the picture began comes once more: a pause waits while the game sends nothing
        const uint8_t held[] = {0x90, 0, 0}, again[] = {kAgain, sizeof held};
        g.commands(held, sizeof held);
        g.commands(again, sizeof again);
        g.wait_until_drawn(g.position());
        g.commands(held, sizeof held);
    }
    g.wait_until_drawn(g.position());
    g.stop();
    t.join();
    CHECK(seen.size() == 1200);
    for (uint32_t i = 0; i < 600; ++i) CHECK(seen[2 * i] == word(i % 2 ? 77.0f : float(i / 2 & 0xFF)) && seen[2 * i + 1] == seen[2 * i]);
}

void test_damaged_frames() {
    using namespace gx;
    std::mt19937 rng(8);
    Bytes mem(0x1000);
    size_t errors = 0, draws = 0;
    for (int round = 0; round < 20000; ++round) {
        for (int i = 0; i < 64; ++i) mem[rng() % mem.size()] = uint8_t(rng());
        Stream s = start();
        for (int i = 0; i < 40; ++i) {
            switch (rng() % 8) {
            case 0: s.bp(uint8_t(rng()), rng()); break;
            case 1: s.xf(xf::kColorCount + rng() % (xf::kEnd - xf::kColorCount), {uint32_t(rng()), uint32_t(rng())}); break;
            case 2: s.xf(rng() % 0x680, {uint32_t(rng()), uint32_t(rng()), uint32_t(rng())}); break;
            case 3: s.cp(uint8_t(cp::kArrayBase + rng() % 32), rng() % 0x1100); break;
            case 4: {
                // parts of any kind, in formats that mostly exist
                s.cp(cp::kVertexParts0, (rng() % 4 ? 0 : rng() % 512) | (1 + rng() % 3) << 9 | (rng() % 0x40) << 11).cp(cp::kVertexParts1, rng() & rng() & 0xFFFF);
                s.cp(cp::kFormatA, rng() & (rng() % 16 ? 0xFFB6EFF7 : ~0u)).cp(cp::kFormatB, rng() & 0xB7EDFBF7).cp(cp::kFormatC, rng() & 0xFBFDFEFF);
                break;
            }
            default: {
                Output none;  // only to know the size of a vertex
                Parser p(view(mem), none);
                if (!p.feed(s.data(), s.size())) break;
                const int size = p.registers().vertex_size(0);
                const uint32_t n = rng() % 12;
                if (size < 0) break;
                s.u8(0x80 | rng() % 8 << 3).u16(n);
                const bool low = rng() % 2;
                for (uint32_t k = 0; k < n * uint32_t(size); ++k) s.u8(low ? rng() % 8 : rng());
            }
            }
        }
        const Bytes exact(mem);
        const Built b = build(exact, s);
        for (const Frame& f : b.frames) check_frame(f, b.pipelines, b.cached);
        check_frame(b.rest, b.pipelines, b.cached);
        errors += !b.error.empty();
        draws += b.rest.objects.size();
    }
    CHECK(errors > 1000 && draws > 10000);
}

// Large surfaces are decided in blocks. Drawn piece by piece, with a small part of the picture let through each time,
// the same surface is looked at pixel by pixel.
void test_large_boxes() {
    using namespace gx;
    constexpr uint32_t kTexels = 128;  // I8, at 0x1000
    std::mt19937 rng(9);
    const auto below = [&](uint32_t n) { return rng() % n; };
    uint32_t some = 0, none = 0;
    for (int round = 0; round < 400; ++round) {
        Bytes mem(0x10000, uint8_t(below(3) ? 0 : below(256)));
        for (uint32_t n = below(4); n; --n)
            for (uint32_t at = below(kTexels * kTexels), size = below(60); size; --size) mem[0x1000 + (at + size) % (kTexels * kTexels)] = uint8_t(below(256));
        Registers r = Format{.parts = 1 << 9 | 1 << 13, .coords = 1, .a = 1u << 30 | 4 << 1 | 1 | 5 << 14 | 1 << 21 | 4 << 22}.registers();
        const auto xf = [&](uint32_t at, const std::vector<float>& v) {
            for (float f : v) {
                const uint32_t w = word(f);
                r.write_xf(at++, &w, 1);
            }
        };
        const auto xf_word = [&](uint32_t at, uint32_t w) { r.write_xf(at, &w, 1); };
        xf(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
        xf(240, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
        xf(xf::kViewport, {320, -240, 1, 320 + 342, 240 + 342, 1});
        xf(xf::kProjection, {1, 0, 1, 0, -0.01f, -0.5f});  // with a depth
        xf_word(xf::kMatrixIndex0, 60 << 6);
        xf_word(xf::kAlphaControl, 1);
        xf_word(xf::kTexGenCount, 1);
        xf_word(xf::kTexGen, 5 << 7);
        r.write_bp(bp::kTexCoordScale, kTexels - 1);
        r.write_bp(bp::kTexCoordScale + 1, kTexels - 1);
        r.write_bp(bp::kScissorOffset, 171 | 171 << 10);
        r.write_bp(0x80, below(3) | below(3) << 2 | below(2) << 4);
        r.write_bp(0x88, (kTexels - 1) | (kTexels - 1) << 10 | uint32_t(TextureFormat::I8) << 20);
        r.write_bp(0x94, 0x1000 >> 5);
        r.write_bp(bp::kTevOrder, 1 << 6);
        r.write_bp(bp::kTevColorIn + 1, 7 << 13 | 4 << 10 | 5 << 7 | 7 << 4 | 1 << 19);  // texture x colour
        r.write_bp(bp::kTevSwapAndConstants, 0 | 1 << 2);
        r.write_bp(bp::kTevSwapAndConstants + 1, 2 | 3 << 2);
        r.write_bp(bp::kAlphaTest, below(256) | (below(2) ? 4 : below(8)) << 16 | 7 << 19);
        Stream quad;
        const uint32_t alpha = below(2) ? 255 : below(256), times = 1 + below(4);
        for (int corner = 0; corner < 4; ++corner) {
            const float right = corner == 1 || corner == 2, low = corner > 1, depth = 1 + float(below(3)) / 2, x = right * 1.6f - 0.8f + float(below(100)) / 500, y = 0.8f - low * 1.6f + float(below(100)) / 500;
            quad.u32(word(x * depth)).u32(word(y * depth)).u32(word(-depth)).u32(0xFFFFFF00 | (below(4) ? alpha : below(256)));
            quad.u32(word((right - 0.1f) * float(times))).u32(word((low - 0.1f) * float(times)));
        }
        const auto draw = [&](BoundingBox& b, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
            r.write_bp(bp::kScissorTopLeft, (342 + y0) | (342 + x0) << 12);
            r.write_bp(bp::kScissorBottomRight, (342 + y1 - 1) | (342 + x1 - 1) << 12);
            b.draw(r, {Primitive::Quads, 0, 4, 24, quad.data(), nullptr, 0});
        };
        BoundingBox whole(view(mem)), pieces(view(mem));
        for (BoundingBox* b : {&whole, &pieces}) b->action(r, bp::kBoxLeftRight, 1023), b->action(r, bp::kBoxTopBottom, 1023);
        draw(whole, 0, 0, 640, 480);
        for (uint32_t y = 0; y < 480; y += 20)
            for (uint32_t x = 0; x < 640; x += 40) draw(pieces, x, y, x + 40, y + 20);
        const BoundingBox::Box a = whole.box(), b = pieces.box();
        CHECK(a.left == b.left && a.right == b.right && a.top == b.top && a.bottom == b.bottom && !whole.unsure());
        ++(a.left > a.right ? none : some);
    }
    CHECK(some > 100 && none > 50);
}

void test_moves() {
    using namespace gx;
    Pipeline p{};
    p.layout = part::kPosition, p.blend = 8, p.alpha_test = 7 | 7 << 3;  // opaque triangles
    const std::vector<Pipeline> pipelines{p};
    const std::vector<uint32_t> cached(9);
    const std::vector<Row> more;
    const std::vector<bool> skip(1);
    std::vector<ToPicture> at(1);
    at[0].times = {1, 1, 1};
    Moves moves;
    // objects that are all drawn with the same list, at these pixels of a picture that is 640 wide
    const auto take = [&](const std::vector<float>& places, bool flat = true) {
        Frame f;
        View v{};
        v.projection[0] = v.projection[2] = word(1), v.projection[6] = flat;
        f.views.push_back(v), f.states.emplace_back();
        for (float x : places) {
            f.objects.push_back({0, uint32_t(f.rows.size()), Object::kNone, 0});
            f.identities.push_back({0x80001000, 0, uint32_t(f.identities.size()), 3, Primitive::Triangles});
            f.rows.push_back({word(1), 0, 0, word(x / 320)}), f.rows.push_back({0, word(1), 0, 0}), f.rows.push_back({0, 0, word(1), word(-1)});
        }
        f.draws.push_back({0, 3 * uint32_t(places.size()), 0, uint32_t(places.size()), 0, 0, 0, 0, false});
        return moves.take({f, pipelines, cached, at, more, skip, 0, 1, 1, 640, 480});
    };
    const auto before = [&](size_t n) { return std::lround(moves.things[n].before.clip[0][3] * 320); };
    using enum Moves::Way;
    CHECK(take({-100, 100}) == First);
    CHECK(take({-95, 105}) == Moves::Way::Moves && before(0) == -100 && before(1) == 100);
    CHECK(take({-95, 105}) == Stands);
    // one is gone: the other is found where it was
    CHECK(take({100}) == Moves::Way::Moves && moves.counts.found == 1 && before(0) == 105);
    CHECK(take({100}) == Stands);
    // it does not slide to another place, it is there
    CHECK(take({-100}) == Jump && moves.counts.jumped == 1 && before(0) == -100);
    CHECK(take({-100}, false) == OtherView);
    moves.forget();
    CHECK(take({-90}, false) == First);

    // Objects that differ in the alpha of their vertices, in the same call or in the next one with the same state.
    Pipeline faded = p;
    faded.layout |= part::kColor0, faded.blend |= 1 | 4 << 8 | 5 << 5, faded.stages = 1, faded.alpha_control[0] = 1;
    faded.alpha_in[0] = 7 << 13 | 7 << 10 | 7 << 7 | 5 << 4 | 1 << 19;  // that of the colour
    faded.order[0] = 7;
    const auto drawn = [&](const std::vector<std::vector<uint32_t>>& calls) {
        Frame f;
        View v{};
        v.projection[0] = v.projection[2] = word(1), v.projection[6] = 1;
        f.views.push_back(v), f.states.emplace_back();
        f.rows = {{word(1), 0, 0, 0}, {0, word(1), 0, 0}, {0, 0, word(1), word(-1)}};
        std::vector<uint32_t> vertices;
        for (const auto& alphas : calls) {
            f.draws.push_back({3 * uint32_t(f.objects.size()), 3 * uint32_t(alphas.size()), uint32_t(f.objects.size()), uint32_t(alphas.size()), 0, 0, 0, 0, false});
            for (const uint32_t a : alphas) {
                f.objects.push_back({uint32_t(vertices.size()), 0, Object::kNone, 0});
                f.identities.push_back({0x80001000, 0, uint32_t(f.identities.size()), 3, Primitive::Triangles});
                for (int i = 0; i < 3; ++i) vertices.insert(vertices.end(), {0, 0, 0, a << 24});
            }
        }
        const std::vector<ToPicture> places(calls.size(), at[0]);
        const std::vector<bool> none(calls.size());
        moves.forget();
        moves.take({f, {faded}, vertices, places, more, none, 0, uint32_t(calls.size()), uint32_t(calls.size()), 640, 480});
        std::vector<std::array<uint32_t, 5>> all;
        for (const Moves::Draw& d : moves.draws) all.push_back({d.call, d.first_thing + d.first_object, d.objects, d.first_index, d.index_count});
        return all;
    };
    using Parts = std::vector<std::array<uint32_t, 5>>;
    CHECK(drawn({{0, 255}}) == (Parts{{0, 1, 1, 3, 3}}));
    CHECK(drawn({{255, 0, 0, 255, 255}}) == (Parts{{0, 0, 1, 0, 3}, {0, 3, 2, 9, 6}}));
    CHECK(drawn({{0}, {255}}) == (Parts{{1, 0, 1, 3, 3}}));
    CHECK(drawn({{255}, {0}}) == (Parts{{0, 0, 1, 0, 3}}));
}

void test_bounding_box() {
    using namespace gx;
    test_large_boxes();
    // a picture of 640 x 480; its corners are at -1 and 1; vertices: three floats and a colour
    Registers r = Format{.parts = 1 << 9 | 1 << 13, .a = 1u << 30 | 4 << 1 | 1 | 5 << 14}.registers();
    const auto xf = [&](uint32_t at, const std::vector<float>& v) {
        for (float f : v) {
            const uint32_t w = word(f);
            r.write_xf(at++, &w, 1);
        }
    };
    const uint32_t yes = 1;
    xf(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
    xf(xf::kViewport, {320, -240, 1, 320 + 342, 240 + 342, 1});
    xf(xf::kProjection, {1, 0, 1, 0, 0, -0.5f});
    r.write_xf(xf::kProjection + 6, &yes, 1);
    r.write_xf(xf::kAlphaControl, &yes, 1);
    r.write_bp(bp::kScissorOffset, 171 | 171 << 10);
    r.write_bp(bp::kScissorTopLeft, 342 | 342 << 12);
    r.write_bp(bp::kScissorBottomRight, (342 + 479) | (342 + 639) << 12);
    r.write_bp(bp::kTevColorIn + 1, 7 << 13 | 7 << 10 | 7 << 7 | 5 << 4 | 1 << 19);  // the alpha of the colour
    r.write_bp(bp::kTevSwapAndConstants, 0 | 1 << 2);
    r.write_bp(bp::kTevSwapAndConstants + 1, 2 | 3 << 2);
    const auto test = [&](uint32_t how) { r.write_bp(bp::kAlphaTest, 127 | how << 16 | 7 << 19); };
    test(7);

    // from pixel 100, 40 to pixel 300, 200; its alpha grows from the left to the right
    Stream quad;
    for (const auto& [x, y] : {std::pair{100, 40}, {300, 40}, {300, 200}, {100, 200}})
        quad.u32(word(float(x) / 320 - 1)).u32(word(1 - float(y) / 240)).u32(0).u32(x == 300 ? 0xFF : 0);
    BoundingBox b(Memory{});
    const auto draw = [&] { b.draw(r, {Primitive::Quads, 0, 4, 16, quad.data(), nullptr, 0}); };
    const auto is = [&](int left, int right, int top, int bottom) { return b.box().left == left && b.box().right == right && b.box().top == top && b.box().bottom == bottom; };
    const auto clear = [&] {
        b.action(r, bp::kBoxLeftRight, 1023);
        b.action(r, bp::kBoxTopBottom, 1023);
    };
    draw();
    CHECK(is(1023, 0, 1023, 0));  // nobody asked for it
    clear();
    draw();
    CHECK(is(100, 299, 40, 199));
    clear();
    test(0);
    draw();
    CHECK(is(1023, 0, 1023, 0));
    test(4);
    draw();
    CHECK(is(200, 299, 40, 199));
    // pairs of pixels; the box grows
    r.write_bp(bp::kScissorTopLeft, (342 + 51) | (342 + 151) << 12);
    r.write_bp(bp::kScissorBottomRight, (342 + 60) | (342 + 160) << 12);
    test(7);
    draw();
    CHECK(is(150, 299, 40, 199));
    clear();
    draw();
    CHECK(is(150, 161, 50, 61));
    // one side is left out; clockwise is the front
    clear();
    r.write_bp(bp::kGenMode, 2 << 14);
    draw();
    CHECK(is(1023, 0, 1023, 0));
    r.write_bp(bp::kGenMode, 1 << 14);
    draw();
    CHECK(is(150, 161, 50, 61));
    // after the copy at the end of the picture it stays
    b.action(r, bp::kCopy, 1 << 14);
    r.write_bp(bp::kScissorTopLeft, 342 | 342 << 12);
    draw();
    CHECK(is(150, 161, 50, 61) && b.unsure() == 0);

    // the alpha comes from a texture whose bytes are only on the graphics chip until somebody asks
    Bytes mem(0x2000);
    BoundingBox c(view(mem));
    int asked = 0;
    c.set_bring([&](uint32_t address, uint32_t size) {
        CHECK(address == 0x1000 && size == 64);
        ++asked;
        std::fill_n(mem.begin() + address, size, 0xFF);
    });
    r.write_bp(bp::kScissorBottomRight, (342 + 479) | (342 + 639) << 12);
    r.write_bp(bp::kGenMode, 1);  // one texture coordinate
    r.write_xf(xf::kTexGenCount, &yes, 1);
    r.write_bp(bp::kTevOrder, 1 << 6);
    r.write_bp(bp::kTevColorIn + 1, 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19);  // the alpha of the texture
    r.write_bp(0x88, 7 | 7 << 10 | uint32_t(TextureFormat::I8) << 20);
    r.write_bp(0x94, 0x1000 >> 5);
    test(4);
    c.action(r, bp::kBoxLeftRight, 1023), c.action(r, bp::kBoxTopBottom, 1023);
    c.draw(r, {Primitive::Quads, 0, 4, 16, quad.data(), nullptr, 0});
    CHECK(asked == 1 && c.box().left == 100 && c.box().right == 299 && c.box().top == 40 && c.box().bottom == 199);

    // and from a palette
    std::fill_n(mem.begin() + 0x1800, 32, 0xFF);
    BoundingBox d(view(mem));
    r.write_bp(0x88, 7 | 7 << 10 | uint32_t(TextureFormat::C8) << 20);
    r.write_bp(0x94, 0);  // all of them the first colour
    r.write_bp(0x98, 0);  // IA8
    r.write_bp(bp::kPaletteSource, 0x1800 >> 5);
    d.action(r, bp::kPaletteLoad, 1 << 10);
    d.action(r, bp::kBoxLeftRight, 1023), d.action(r, bp::kBoxTopBottom, 1023);
    d.draw(r, {Primitive::Quads, 0, 4, 16, quad.data(), nullptr, 0});
    CHECK(d.box().left == 100 && d.box().right == 299 && d.box().top == 40 && d.box().bottom == 199);
}

namespace {

// A copy of width x height pixels from the upper left corner; `kind` is a CopyShape::Kind.
Stream& copy(Stream& s, uint32_t address, uint32_t width, uint32_t height, uint32_t kind, uint32_t stride, uint32_t more = 0) {
    using namespace gx;
    return s.bp(bp::kCopyTopLeft, 0).bp(bp::kCopySize, (width - 1) | (height - 1) << 10).bp(bp::kCopyAddress, address >> 5).bp(bp::kCopyStride, stride >> 5).bp(bp::kCopy, (kind & 7) << 4 | (kind >> 3) << 3 | more);
}
// a triangle with this texture
Stream& textured(Stream& s, uint32_t address, uint32_t width, uint32_t height, gx::TextureFormat format) {
    return s.bp(0x88, (width - 1) | (height - 1) << 10 | uint32_t(format) << 20).bp(0x94, address >> 5).draw(0x90, 3, 9);
}

// Commands in pieces, a processor that reads and writes in between, and a renderer that fills copies with a value.
struct CopyRun {
    Bytes mem;
    std::vector<gx::Frame> frames;
    std::vector<uint32_t> written;  // numbers
    uint8_t value = 1;              // of the bytes of the next copy that is written
    gx::FrameBuilder f{view(mem), [this](gx::Frame& x) {
                           check_frame(x, f.pipelines(), f.vertex_cache().words());
                           frames.push_back(x);
                       }};
    gx::Parser p{view(mem), f};
    explicit CopyRun(size_t size = 0x10000) : mem(size) {
        f.set_copy_writer([this](const gx::Copies::Made& c) {
            for (uint32_t y = 0; y < c.shape.rows; ++y) std::fill_n(mem.begin() + c.shape.address + y * c.shape.stride, c.shape.row_bytes, value);
            ++value;
            written.push_back(c.number);
        });
        run(start().xf(gx::xf::kTexGenCount, {1}).bp(gx::bp::kTevOrder, 0x40).bp(gx::bp::kTevColorIn, 8));
    }
    void run(const Bytes& s) { CHECK(p.feed(s.data(), s.size())); }
    uint32_t texture() const { return f.frame().textures.back().slot[0].texture; }
    uint32_t last_copy() const { return f.frame().copies.back().texture; }
    void write(uint32_t at, uint8_t v) {
        mem[at] = v;
        f.memory_written(at, 1);
    }
};

}  // namespace

void test_textures_beside_the_picture() {
    // They are there when the list comes into the picture, however long that takes.
    using namespace gx;
    CopyRun r;
    Stream list;
    list.draw(0x90, 3, 9);
    while (list.size() % 32) list.u8(0);
    put(r.mem, 0x100, list);
    const auto drawn = [&](float x) {
        const auto words = [](std::vector<float> v) {
            std::vector<uint32_t> w;
            for (float f : v) w.push_back(std::bit_cast<uint32_t>(f));
            return w;
        };
        r.frames.clear();
        r.run(Stream().bp(0x88, 7 | 7 << 10 | uint32_t(TextureFormat::I8) << 20).bp(0x94, 0x1000 >> 5).xf(xf::kMatrices, words({0.0001f, 0, 0, x, 0, 0.0001f, 0, 0, 0, 0, 0.0001f, -10}))
                  .xf(xf::kProjection, words({1, 0, 1, 0, -0.01f, -0.5f})).xf(xf::kProjection + 6, {1}).call(0x80000100, uint32_t(list.size())).bp(bp::kCopy, 0x4000));
        CHECK(r.frames.size() == 1);
        const Frame& f = r.frames[0];
        CHECK(f.beside.size() == (f.draws.empty() ? 1 : 0));
        if (f.draws.empty()) CHECK(f.beside[0].pipeline < r.f.pipelines().size() && f.textures.at(f.beside[0].textures).used == 1);
        return std::pair(f.objects.size(), f.new_textures.size());
    };
    CHECK(drawn(5) == std::pair(size_t(0), size_t(1)));
    for (int i = 0; i < 400; ++i) CHECK(drawn(5) == std::pair(size_t(0), size_t(0)));
    CHECK(drawn(0) == std::pair(size_t(1), size_t(0)));
}

void test_copies() {
    using namespace gx;
    {  // sizes and formats
        struct { uint32_t kind; TextureFormat format; uint32_t row_bytes, rows; } const all[] = {
            {0, TextureFormat::I4, 32 * 3, 3}, {1, TextureFormat::I8, 32 * 3, 5}, {2, TextureFormat::IA4, 32 * 3, 5}, {3, TextureFormat::IA8, 32 * 5, 5},
            {4, TextureFormat::RGB565, 32 * 5, 5}, {5, TextureFormat::RGB5A3, 32 * 5, 5}, {6, TextureFormat::RGBA8, 64 * 5, 5}, {7, TextureFormat::I8, 32 * 3, 5},
            {8, TextureFormat::I8, 32 * 3, 5}, {9, TextureFormat::I8, 32 * 3, 5}, {10, TextureFormat::I8, 32 * 3, 5}, {11, TextureFormat::IA8, 32 * 5, 5}, {12, TextureFormat::IA8, 32 * 5, 5}};
        for (const auto& a : all) {
            for (const uint32_t half : {0u, 1u}) {
                Copy c{};
                c.size = ((half ? 33 : 17) - 1) | ((half ? 34 : 17) - 1) << 10;
                c.stride = 0x400 >> 5;
                c.control = (a.kind & 7) << 4 | (a.kind >> 3) << 3 | half << 9;
                const CopyShape s(c);
                CHECK(s.exists && s.width == 17 && s.height == 17 && s.format == a.format && s.row_bytes == a.row_bytes && s.rows == a.rows && s.size() == (a.rows - 1) * 0x400 + a.row_bytes);
            }
        }
        Copy c{};
        c.source = 600 | 500 << 10;
        c.size = 99 | 99 << 10;
        c.stride = 1;
        CHECK(CopyShape(c).width == 40 && CopyShape(c).height == 28);  // the rest lies outside
        c.source = 640;
        CHECK(!CopyShape(c).exists);
    }
    {  // the game copies a copy for the graphics chip: both places have its picture, until something new is in one of them
        CopyRun r;
        const auto seen = [&](uint32_t at) {
            Stream s;
            r.run(textured(s, at, 32, 32, TextureFormat::RGBA8));
            return r.texture();
        };
        Stream s;
        r.run(copy(s, 0x1000, 32, 32, 6, 0x200));
        const uint32_t first = r.last_copy();
        CHECK(!r.f.copied(0x6000, 0x1000, 0x800) && !r.f.copied(0x6000, 0x2000, 0x1000) && !r.f.copied(0x1800, 0x1000, 0x1000));  // a part, something else, over itself
        CHECK(r.f.copied(0x80006000, 0x80001000, 0x1000) && r.f.copies().size() == 2);
        r.f.memory_written(0x80006000, 0x1000);  // as the game says it after each of its copies
        CHECK(seen(0x6000) == first && seen(0x1000) == first && r.written.empty());
        Stream t;
        r.run(copy(t, 0x1000, 32, 32, 6, 0x200));  // the next picture at the first place
        const uint32_t second = r.last_copy();
        CHECK(second != first && seen(0x1000) == second && seen(0x6000) == first);
        CHECK(r.f.copied(0x6000, 0x1000, 0x1000) && seen(0x6000) == second && r.f.copies().size() == 2);
        r.f.cpu_will_read(0x6000, 4);
        CHECK(r.written.size() == 1 && r.mem[0x6000] == 1 && r.mem[0x6FFF] == 1 && r.mem[0x1000] == 0 && seen(0x1000) == second);
        CHECK(!r.f.copied(0x3000, 0x6000, 0x1000));  // memory has it
        r.write(0x6000, 9);
        CHECK(seen(0x6000) != second && seen(0x1000) == second);
        r.f.cpu_will_read(0x1000, 4);
        CHECK(r.written.size() == 2 && r.mem[0x1000] == 2);
    }
    {  // the copy is the texture, and nothing is written
        CopyRun r;
        Stream s;
        r.run(textured(copy(s, 0x1000, 32, 32, 6, 0x200), 0x1000, 32, 32, TextureFormat::RGBA8));
        const uint32_t n = r.last_copy();
        CHECK(n != Copies::kNone && r.texture() == n && r.written.empty() && r.f.frame().new_textures.empty() && r.f.copy_waits(0x1100, 4) && !r.f.copy_waits(0x5000, 4));
        r.run(copy(s = {}, 0x1000, 32, 32, 6, 0x200).bp(bp::kCopy, 0x4000));
        CHECK(r.frames.size() == 1 && r.frames[0].complete() && r.frames[0].copies[1].texture == n);  // one picture for one place
        // the game writes the same bytes again, then others
        r.write(0x1234, 0);
        r.run(textured(s = {}, 0x1000, 32, 32, TextureFormat::RGBA8));
        CHECK(r.texture() == n);
        r.write(0x1234, 5);
        r.run(textured(s = {}, 0x1000, 32, 32, TextureFormat::RGBA8));
        CHECK(r.texture() != n && r.written.empty() && r.f.frame().new_textures.size() == 1 && !r.f.copy_waits(0x1000, 0x1000) && r.mem[0x1000] == 0);
        CHECK(std::count(r.f.frame().old_textures.begin(), r.f.frame().old_textures.end(), n) == 1);
        // a write that nobody announces is found in the next frame
        r.run(copy(s = {}, 0x1000, 32, 32, 6, 0x200).bp(bp::kCopy, 0x4000));
        r.mem[0x1300] = 9;
        r.run(textured(s = {}, 0x1000, 32, 32, TextureFormat::RGBA8));
        CHECK(r.f.frame().new_textures.size() == 1 && r.written.empty());
    }
    {  // read as something else in the same frame: the frame ends, the bytes are written, the draw is in the next one
        CopyRun r;
        Stream s;
        r.run(textured(copy(s.draw(0x90, 3, 9), 0x1000, 32, 32, 6, 0x200), 0x1000, 32, 32, TextureFormat::RGB565));
        CHECK(r.frames.size() == 1 && !r.frames[0].complete() && r.frames[0].draws.size() == 1 && r.frames[0].copies.size() == 1);
        CHECK(r.written.size() == 1 && r.mem[0x1000] == 1 && r.mem[0x1FFF] == 1 && r.mem[0x2000] == 0 && r.f.frame().objects.size() == 1 && r.f.frame().new_textures.size() == 1);
        CHECK(!r.f.copy_waits(0x1000, 0x1000));
        r.run(textured(s = {}, 0x1000, 32, 32, TextureFormat::RGBA8));  // the picture is still there
        CHECK(r.texture() == r.written[0] && r.written.size() == 1);
        r.run(textured(s = {}, 0x1000, 32, 16, TextureFormat::RGBA8));
        CHECK(r.frames.size() == 1 && r.written.size() == 1);
    }
    {  // the capture: the processor reads a copy and puts it somewhere else; a copy to the old place leaves that alone
        CopyRun r;
        Stream s;
        r.run(copy(s, 0x1000, 32, 32, 6, 0x200));
        const uint32_t n = r.last_copy();
        r.f.cpu_will_read(0x80001000, 32);
        CHECK(r.written == std::vector<uint32_t>{n} && r.frames.size() == 1);
        r.f.cpu_will_read(0x1000, 0x1000);
        CHECK(r.written.size() == 1);
        std::copy_n(r.mem.begin() + 0x1000, 0x1000, r.mem.begin() + 0x4000);
        r.f.memory_written(0x4000, 0x1000);
        r.run(textured(s = {}, 0x4000, 32, 32, TextureFormat::RGBA8));
        CHECK(r.texture() == n && r.f.frame().new_textures.empty());
        r.run(textured(copy(s = {}, 0x1000, 32, 32, 6, 0x200), 0x4000, 32, 32, TextureFormat::RGBA8));
        CHECK(r.last_copy() != n && r.texture() == n);
        r.write(0x4000, 77);
        r.run(textured(s = {}, 0x4000, 32, 32, TextureFormat::RGBA8));
        CHECK(r.texture() != n && r.f.frame().new_textures.size() == 1);
        CHECK(std::count(r.f.frame().old_textures.begin(), r.f.frame().old_textures.end(), n) == 1);
    }
    for (const TextureFormat format : {TextureFormat::RGB5A3, TextureFormat::RGB565, TextureFormat::RGBA8}) {
        // a crowd: small pictures are copied once, then each frame loads them to texture memory and draws from there
        CopyRun r;
        const bool wide = format == TextureFormat::RGBA8;  // its texels lie in two places
        const uint32_t row = wide ? 0x200 : 0x100, bytes = row * 8;
        const auto load = [&](Stream& s, uint32_t address, uint32_t line) -> Stream& {
            return s.bp(bp::kPreloadSource, address >> 5).bp(bp::kPreloadSource + 1, line).bp(bp::kPreloadSource + 2, 0x4000 + line).bp(bp::kTexturePreload, (wide ? 3 : 2) << 15 | bytes / 32);
        };
        const auto drawn = [&](Stream& s, uint32_t address, uint32_t line) -> Stream& { return textured(s.bp(0x8C, 1 << 21 | line).bp(0x90, 0x4000 + line), address, 32, 32, format); };
        Stream s;
        r.run(copy(s, 0x1000, 32, 32, uint32_t(format), row));
        const uint32_t first = r.last_copy();
        r.run(copy(s = {}, 0x3000, 32, 32, uint32_t(format), row).bp(bp::kCopy, 0x4000));
        const uint32_t second = r.frames.back().copies[1].texture;
        for (int i = 0; i < 700; ++i) {
            r.run(load(load(s = {}, 0x1000, 0x100), 0x3000, 0x200));
            r.run(drawn(s = {}, 0x1000, 0x100));
            CHECK(r.texture() == first);
            if (i > 600) {  // one that was not drawn for a long time
                r.run(drawn(s = {}, 0x3000, 0x200));
                CHECK(r.texture() == second);
            }
            CHECK(r.f.frame().new_textures.empty());
            r.run(Stream().bp(bp::kCopy, 0x4000));
        }
        CHECK(r.written == (std::vector<uint32_t>{first, second}));  // read back once
        // the game changes the memory: texture memory has the picture until the next load
        r.write(0x1000, 99);
        r.run(drawn(s = {}, 0x1000, 0x100));
        CHECK(r.texture() == first);
        r.run(drawn(load(s = {}, 0x1000, 0x100), 0x1000, 0x100));
        CHECK(r.texture() != first && r.f.frame().new_textures.size() == 1);
        r.run(drawn(s = {}, 0x3000, 0x200));
        CHECK(r.texture() == second);
    }
    {  // copies whose bytes are loaded to texture memory are in use and do not count as old
        CopyRun r(0x100000);
        Stream s;
        for (uint32_t i = 0; i < 3; ++i) r.run(copy(s = {}, 0x40000 * i, 512, 512, 8, 0x800).bp(bp::kCopy, 0x4000));
        const uint32_t first = r.frames[0].copies[0].texture;
        for (int i = 0; i < 1000; ++i) r.run(Stream().bp(bp::kPreloadSource, 0).bp(bp::kPreloadSource + 1, 0).bp(bp::kTexturePreload, 1 << 15 | 0x2000).bp(bp::kCopy, 0x4000));
        for (int i = 0; i < 310; ++i) r.run(copy(s = {}, 0xC0000, 256, 256, 8, 0x400).bp(bp::kCopy, 0x4000));
        r.run(textured(s = {}, 0, 512, 512, TextureFormat::I8));
        CHECK(r.texture() == first);
    }
    {  // two copies that share memory: the later one lies above; one inside a new one is gone
        CopyRun r;
        Stream s;
        copy(copy(s, 0x1000, 32, 32, 6, 0x200), 0x1800, 32, 32, 6, 0x200);
        r.run(s);
        CHECK(r.f.copies().size() == 2);
        r.f.cpu_will_read(0x1000, 4);
        CHECK(r.written.size() == 2 && r.mem[0x17FF] == 1 && r.mem[0x1800] == 2 && r.mem[0x27FF] == 2);
        r.run(copy(s = {}, 0x1000, 64, 64, 6, 0x400));
        CHECK(r.f.copies().size() == 1);
    }
    {  // rows with gaps; a palette from a copy; a copy that nobody uses goes to memory after a while
        CopyRun r;
        Stream s;
        r.run(copy(s, 0x1000, 32, 32, 8, 0x100));
        r.f.cpu_will_read(0x1700, 1);
        CHECK(r.mem[0x101F + 0x60] == 1 && r.mem[0x1080] == 0 && r.mem[0x1700] == 1 && r.mem[0x177F] == 1 && r.mem[0x1780] == 0);
        r.run(copy(s = {}, 0x2000, 32, 32, 8, 0x80).bp(bp::kPaletteSource, 0x2000 >> 5).bp(bp::kPaletteLoad, 1 << 10));
        CHECK(r.written.size() == 2 && r.mem[0x2000] == 2);
        r.run(copy(s = {}, 0x3000, 32, 32, 8, 0x80));
        const uint32_t n = r.last_copy();
        for (int i = 0; i < 310; ++i) r.run(Stream().bp(bp::kCopy, 0x4000));
        CHECK(r.written.size() == 3 && r.written[2] == n && r.mem[0x3000] == 3 && r.f.copies().size() == 0);
    }
    {  // the game writes between the rows of a copy: the copy stays
        CopyRun r;
        Stream s;
        r.run(copy(s, 0x1000, 32, 32, 8, 0x100));
        r.write(0x1080, 7);
        r.f.cpu_will_read(0x1700, 1);
        CHECK(r.written.size() == 1 && r.mem[0x1000] == 1 && r.mem[0x1080] == 7 && r.mem[0x1700] == 1);
    }
    {  // two copies to one place, and between them a write that nobody announces: the second one is newer
        CopyRun r;
        Stream s;
        r.run(copy(s, 0x1000, 32, 32, 6, 0x200));
        r.mem[0x1300] = 9;
        r.run(copy(s = {}, 0x1000, 32, 32, 6, 0x200).bp(bp::kCopy, 0x4000));
        const uint32_t n = r.f.frame().copies.empty() ? r.frames.back().copies[1].texture : r.last_copy();
        r.run(textured(s = {}, 0x1000, 32, 32, TextureFormat::RGBA8));
        CHECK(r.texture() == n && r.f.frame().new_textures.empty());
    }
    {  // the later one of two overlapping copies is gone: the picture of the older one is still not what was there
        CopyRun r;
        Stream s;
        r.run(copy(s, 0x1000, 32, 32, 6, 0x200));
        const uint32_t n = r.last_copy();
        r.run(copy(s = {}, 0x1800, 32, 32, 6, 0x200));
        r.write(0x2400, 7);
        r.run(textured(s = {}, 0x1000, 32, 32, TextureFormat::RGBA8));
        CHECK(r.f.copies().size() == 1 && r.texture() != n && r.written == std::vector<uint32_t>{n});
    }
    {  // reading ends the frame in which an old copy would be put away: each one is written once
        CopyRun r;
        Stream s;
        r.run(copy(s, 0x1000, 32, 32, 6, 0x200));
        for (int i = 0; i < 300; ++i) r.run(Stream().bp(bp::kCopy, 0x4000));
        CHECK(r.f.copies().size() == 1);
        r.run(copy(s = {}, 0x1800, 32, 32, 6, 0x200));
        r.f.cpu_will_read(0x1800, 4);
        CHECK(r.written.size() == 2 && r.mem[0x17FF] == 1 && r.mem[0x1800] == 2 && r.f.copies().size() == 2);
    }
    {  // without a place, without a format, outside memory
        CopyRun r;
        Stream s;
        copy(copy(copy(s, 0x1000, 32, 32, 6, 0), 0x1000, 32, 32, 13, 0x200), 0xFF00, 32, 32, 6, 0x200);
        r.run(s);
        for (const Copy& c : r.f.frame().copies) CHECK(c.texture == Copies::kNone);
        CHECK(r.f.copies().size() == 0);
    }
}
