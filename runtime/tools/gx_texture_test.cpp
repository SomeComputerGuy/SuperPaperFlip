// SPDX-License-Identifier: MPL-2.0
// Tests of decoded textures, their names and their cache (runtime/src/gx) with small data made here.
#include <algorithm>
#include <cstring>
#include <memory>
#include <random>
#include <string>

#include "gx/empty_cells.h"
#include "gx/hash.h"
#include "gx/texture_cache.h"
#include "gx_test.h"

namespace {

using gx::PaletteFormat;
using gx::TextureFormat;
using Texels = std::vector<uint32_t>;

// in blocks of memory of exactly the right size, for the address sanitizer
Texels decode(TextureFormat f, uint32_t w, uint32_t h, const Bytes& data, const Bytes& palette = {}, PaletteFormat p = PaletteFormat::IA8) {
    CHECK(data.size() == gx::texture_level_bytes(f, w, h) && palette.size() == 2 * gx::palette_entries(f));
    const std::unique_ptr<uint8_t[]> d(new uint8_t[data.size()]), e(new uint8_t[palette.size()]);
    std::copy(data.begin(), data.end(), d.get());
    std::copy(palette.begin(), palette.end(), e.get());
    Texels out(size_t(w) * h);
    gx::decode_texture(f, w, h, d.get(), e.get(), p, out.data());
    return out;
}
constexpr uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a) { return r | g << 8 | b << 16 | a << 24; }

Bytes counted(size_t n, uint32_t step = 1) {
    Bytes b(n);
    for (size_t i = 0; i < n; ++i) b[i] = uint8_t(i * step);
    return b;
}

struct Slot {
    gx::Registers r;
    void set(TextureFormat f, uint32_t w, uint32_t h, uint32_t address, uint32_t palette = 0, uint32_t mode0 = 0, uint32_t mode1 = 0) {
        r.write_bp(0x80, mode0);
        r.write_bp(0x84, mode1);
        r.write_bp(0x88, (w - 1) | (h - 1) << 10 | uint32_t(f) << 20);
        r.write_bp(0x94, address >> 5);
        r.write_bp(0x98, palette);
    }
};
struct Cache {
    Bytes mem;
    gx::MemoryWatch watch;
    gx::TextureCache cache;
    std::vector<gx::NewTexture> fresh;
    Texels texels;
    std::vector<uint32_t> gone;
    std::string why;
    explicit Cache(size_t size) : mem(size), watch({mem.data(), uint32_t(size), nullptr, 0}), cache(watch) {}
    uint32_t find(const Slot& s) { return cache.find(s.r, 0, fresh, texels, gone, why); }
    void frame() {
        fresh.clear();
        texels.clear();
        gone.clear();
        watch.next_frame();
        cache.next_frame(gone);
    }
};

}  // namespace

void test_texture_formats() {
    // Where the texels of a block are: with numbers that count up, each texel tells its place.
    Texels t = decode(TextureFormat::I8, 16, 8, counted(128));
    CHECK(t[0] == 0 && t[1] == 0x01010101 && t[8] == 32 * 0x01010101 && t[16] == 8 * 0x01010101 && t[16 * 4] == 64 * 0x01010101 && t[16 * 7 + 15] == 127 * 0x01010101);
    t = decode(TextureFormat::I4, 8, 8, counted(32, 0x11));  // 00 11 22 33 ..
    CHECK(t[0] == 0 && t[2] == 0x11111111 && t[7] == 0x33333333 && t[8] == 0x44444444 && t[63] == 0xFFFFFFFF);
    Bytes b(32);
    b[0] = 0x3C;
    t = decode(TextureFormat::I4, 8, 8, b);
    CHECK(t[0] == 0x33333333 && t[1] == 0xCCCCCCCC);
    CHECK(decode(TextureFormat::IA4, 8, 4, b)[0] == rgba(0xCC, 0xCC, 0xCC, 0x33));
    b[1] = 0x80;
    CHECK(decode(TextureFormat::IA8, 4, 4, b)[0] == rgba(0x80, 0x80, 0x80, 0x3C));
    b[0] = 0x84, b[1] = 0x10, b[2] = 0xF8, b[3] = 0x00, b[8] = 0x00, b[9] = 0x1F;
    t = decode(TextureFormat::RGB565, 4, 4, b);
    CHECK(t[0] == rgba(0x84, 0x82, 0x84, 255) && t[1] == rgba(255, 0, 0, 255) && t[4] == rgba(0, 0, 255, 255));
    b[0] = 0xC2, b[1] = 0x10, b[2] = 0x0F, b[3] = 0x21, b[8] = 0x50, b[9] = 0x08;
    t = decode(TextureFormat::RGB5A3, 4, 4, b);
    CHECK(t[0] == rgba(0x84, 0x84, 0x84, 255) && t[1] == rgba(0xFF, 0x22, 0x11, 0) && t[4] == rgba(0, 0, 0x88, 0xB6));
    t = decode(TextureFormat::RGBA8, 8, 4, counted(128));
    CHECK(t[0] == rgba(1, 32, 33, 0) && t[3] == rgba(7, 38, 39, 6) && t[8] == rgba(9, 40, 41, 8) && t[4] == rgba(65, 96, 97, 64));

    // CMPR: four quarters; colours in between at 3/8 and 5/8, or half with a texel without alpha
    b.assign(32, 0);
    const Bytes four{0xF8, 0x00, 0x00, 0x1F, 0x1B, 0, 0, 0xE4}, three{0x00, 0x1F, 0xF8, 0x00, 0x1B, 0, 0, 0};
    std::copy(four.begin(), four.end(), b.begin());
    std::copy(three.begin(), three.end(), b.begin() + 24);
    t = decode(TextureFormat::CMPR, 8, 8, b);
    const uint32_t red = rgba(255, 0, 0, 255), blue = rgba(0, 0, 255, 255);
    CHECK(t[0] == red && t[1] == blue && t[2] == rgba(159, 0, 95, 255) && t[3] == rgba(95, 0, 159, 255) && t[24] == t[3] && t[27] == red);
    CHECK(t[36] == blue && t[37] == red && t[38] == rgba(127, 0, 127, 255) && t[39] == rgba(127, 0, 127, 0));
    CHECK(t[4] == rgba(0, 0, 0, 255) && t[32] == rgba(0, 0, 0, 255));  // the second and third quarter are empty

    // palettes: the index formats, and the three kinds of colour
    Bytes p(32);
    p[2 * 3] = 0x3C, p[2 * 3 + 1] = 0x80, p[2 * 12] = 0xF8;
    b.assign(32, 0);
    b[0] = 0x3C;
    t = decode(TextureFormat::C4, 8, 8, b, p);
    CHECK(t[0] == rgba(0x80, 0x80, 0x80, 0x3C) && t[1] == rgba(0, 0, 0, 0xF8) && t[2] == 0);
    CHECK(decode(TextureFormat::C4, 8, 8, b, p, PaletteFormat::RGB565)[1] == red);
    CHECK(decode(TextureFormat::C4, 8, 8, b, p, PaletteFormat::RGB5A3)[0] == rgba(0xCC, 0x88, 0, 0x6D));
    p.assign(512, 0);
    p[2 * 0x3C] = 0xF8;
    CHECK(decode(TextureFormat::C8, 8, 4, b, p, PaletteFormat::RGB565)[0] == red);
    p.assign(32768, 0);
    p[2 * 0x3FFE] = 0xF8;
    b[0] = 0xFF, b[1] = 0xFE;  // the two upper bits do not count
    CHECK(decode(TextureFormat::C14X2, 4, 4, b, p, PaletteFormat::RGB565)[0] == red);

    // a texture that ends inside a block is the corner of the whole one
    std::mt19937 rng(9);
    for (int round = 0; round < 3000; ++round) {
        uint32_t f = rng() % 15;
        if (!gx::texture_format_exists(f)) continue;
        const TextureFormat format = TextureFormat(f);
        const uint32_t w = 1 + rng() % 20, h = 1 + rng() % 20, W = (w + 7) / 8 * 8, H = (h + 7) / 8 * 8;
        // blocks of the smaller one, put at their places in the larger one
        const uint32_t bw = gx::texture_level_bytes(format, 8, 1) == gx::texture_level_bytes(format, 4, 1) ? 8 : 4;
        const uint32_t bh = gx::texture_level_bytes(format, 1, 8) == gx::texture_level_bytes(format, 1, 4) ? 8 : 4;
        const uint32_t each = gx::texture_level_bytes(format, 1, 1);
        Bytes small(gx::texture_level_bytes(format, w, h)), large(gx::texture_level_bytes(format, W, H)), colors(2 * gx::palette_entries(format));
        for (uint8_t& x : small) x = uint8_t(rng());
        for (uint8_t& x : colors) x = uint8_t(rng());
        const uint32_t across = (w + bw - 1) / bw;
        for (uint32_t i = 0; i < small.size() / each; ++i)
            std::copy_n(small.begin() + long(i * each), each, large.begin() + long((i / across * (W / bw) + i % across) * each));
        CHECK(large.size() == size_t(W / bw) * (H / bh) * each);
        const PaletteFormat pf = PaletteFormat(rng() % 3);
        const Texels a = decode(format, w, h, small, colors, pf), c = decode(format, W, H, large, colors, pf);
        for (uint32_t y = 0; y < h; ++y) CHECK(std::equal(a.begin() + y * w, a.begin() + (y + 1) * w, c.begin() + y * W));
    }
}

void test_texture_names() {
    // published values of XXH64 with seed 0
    CHECK(gx::hash64("", 0) == 0xEF46DB3751D8E999 && gx::hash64("a", 1) == 0xD24EC4F1A98C6E5B && gx::hash64("abc", 3) == 0x44BC2CF5AD770999);
    CHECK((gx::TextureName{0x1D6FDAD80B7DCD8A, 0, 40, 40, TextureFormat::CMPR, false}.string() == "tex1_40x40_1d6fdad80b7dcd8a_14"));
    CHECK((gx::TextureName{1, 2, 1024, 8, TextureFormat::C8, true}.string() == "tex1_1024x8_m_0000000000000001_0000000000000002_9"));

    // the palette hash covers the entries from the lowest to the highest index in use
    Cache c(0x10000);
    for (size_t i = 0; i < 0x8000; ++i) c.mem[0x8000 + i] = uint8_t(i * 5 + i / 256);
    CHECK(c.cache.load_palette(0x80008000, 1024 << 10));
    Slot s;
    s.set(TextureFormat::C4, 8, 8, 0x1000);
    std::fill_n(c.mem.begin() + 0x1000, 32, uint8_t(0x35));
    c.mem[0x1007] = 0x74;
    c.find(s);
    CHECK(c.fresh[0].name.texture == gx::hash64(&c.mem[0x1000], 32) && c.fresh[0].name.palette == gx::hash64(&c.mem[0x8000 + 6], 10));
    s.set(TextureFormat::C8, 8, 4, 0x2000, 3 | 2 << 10);  // place 3: entry 48
    c.mem[0x2003] = 200;
    c.find(s);
    CHECK(c.fresh[1].name.palette == gx::hash64(&c.mem[0x8000 + 96], 402));
    s.set(TextureFormat::C14X2, 4, 4, 0x3000);
    std::fill_n(c.mem.begin() + 0x3000, 32, uint8_t(0x41));  // 0x4141 is entry 0x141, which counts as 0x100
    c.find(s);
    CHECK(c.fresh[2].name.palette == gx::hash64(&c.mem[0x8000 + 0x200], 2));
}

void test_texture_cache() {
    std::mt19937 rng(10);
    Cache c(0x20000);
    for (uint8_t& b : c.mem) b = uint8_t(rng());
    Slot s;
    s.set(TextureFormat::RGB565, 16, 16, 0x1000);
    const uint32_t a = c.find(s);
    CHECK(a != gx::TextureCache::kNone && c.fresh.size() == 1 && c.fresh[0].number == a && c.texels.size() == 256);
    CHECK(c.find(s) == a && c.fresh.size() == 1);
    c.frame();
    CHECK(c.find(s) == a && c.fresh.empty());
    // something else in the same block, then the texture
    c.mem[0x1000 + 512] ^= 1;
    c.watch.written(0x1000 + 512, 1);
    CHECK(c.find(s) == a && c.cache.stats().looked_again == 1);
    c.mem[0x1000 + 511] ^= 1;
    c.watch.written(0x1000 + 511, 1);
    const uint32_t b = c.find(s);
    CHECK(b != a && c.fresh.size() == 1 && c.gone == std::vector<uint32_t>{a});
    // filters do not matter, sizes and formats do
    s.set(TextureFormat::RGB565, 16, 16, 0x1000, 0, 0x5);
    CHECK(c.find(s) == b);
    s.set(TextureFormat::RGB5A3, 16, 16, 0x1000);
    const uint32_t d = c.find(s);
    CHECK(d != b && d != a);

    // levels: as many as the register says, but none after 1x1
    auto levels = [&](uint32_t w, uint32_t h, uint32_t largest) {
        c.frame();
        s.set(TextureFormat::I8, w, h, 0x4000 + 32 * (rng() % 64), 0, 1 << 5, largest << 8);
        CHECK(c.find(s) != gx::TextureCache::kNone && c.fresh.size() == 1 && c.fresh[0].name.mipmaps);
        return c.fresh[0].levels;
    };
    CHECK(levels(64, 16, 0) == 1 && levels(64, 16, 16) == 2 && levels(64, 16, 17) == 3 && levels(64, 16, 255) == 7 && levels(1, 1, 255) == 1);
    CHECK(c.texels.size() == 1);
    levels(16, 4, 0xFF);
    CHECK(c.texels.size() == 64 + 16 + 4 + 2 + 1);
    const uint32_t at = s.r.texture(0, 5) << 5;
    Bytes second(c.mem.begin() + at + 64, c.mem.begin() + at + 96);
    const Texels small = decode(TextureFormat::I8, 8, 2, second);
    CHECK(std::equal(small.begin(), small.end(), c.texels.begin() + 64));
    c.mem[at + 64 + 4 * 32 - 32] ^= 1;  // only the last level changes
    c.watch.written(at, 256);
    c.find(s);
    CHECK(c.fresh.size() == 2 && c.fresh[0].name.string() == c.fresh[1].name.string());

    // a palette that changes, one that is loaded again, and one that goes over the end of the texture memory
    c.frame();
    s.set(TextureFormat::C8, 8, 4, 0x3000, 1020 | 1 << 10);
    CHECK(c.cache.load_palette(0x9000, 1020 | 16 << 10));
    const uint32_t v = c.cache.memory_version(), e = c.find(s);
    CHECK(c.cache.load_palette(0x9000, 1020 | 16 << 10) && c.cache.memory_version() == v && c.find(s) == e);
    Bytes palette(c.mem.begin() + 0x9000, c.mem.begin() + 0x9200);
    CHECK(c.texels == decode(TextureFormat::C8, 8, 4, Bytes(c.mem.begin() + 0x3000, c.mem.begin() + 0x3020), palette, PaletteFormat::RGB565));
    CHECK(c.cache.load_palette(0xA000, 0 | 1 << 10) && c.cache.memory_version() != v && c.find(s) != e);
    CHECK(c.cache.load_palette(0x9000 + 4 * 32, 0 | 1 << 10) && c.find(s) == e);  // and back

    // textures that were loaded ahead: their memory may change, and 32-bit texels lie in two places
    c.frame();
    const auto preload = [&](uint32_t address, uint32_t even, uint32_t odd, uint32_t control) {
        s.r.write_bp(0x60, address >> 5);
        s.r.write_bp(0x61, even);
        s.r.write_bp(0x62, odd);
        return c.cache.preload(s.r, control);
    };
    const auto lies_at = [&](uint32_t even, uint32_t odd) { s.r.write_bp(0x8C, 1 << 21 | even), s.r.write_bp(0x90, odd); };
    const Bytes ahead(c.mem.begin() + 0x3000, c.mem.begin() + 0x3080);
    CHECK(preload(0x3000, 0x100, 0, 4) && preload(0x3000, 0x200, 0x4200, 2 | 3 << 15) && !preload(0xFFFFE0, 0, 0, 4));
    std::fill_n(c.mem.begin() + 0x3000, 0x80, uint8_t(0));
    c.watch.written(0x3000, 0x80);
    s.set(TextureFormat::I8, 16, 8, 0x3000);
    lies_at(0x100, 0);
    const uint32_t loaded = c.find(s);
    CHECK(loaded != gx::TextureCache::kNone && c.texels == decode(TextureFormat::I8, 16, 8, ahead) && c.find(s) == loaded);
    c.frame();
    s.set(TextureFormat::RGBA8, 8, 4, 0x3000);
    lies_at(0x200, 0x4200);
    c.find(s);
    CHECK(c.texels == decode(TextureFormat::RGBA8, 8, 4, ahead));
    c.frame();
    CHECK(preload(0x3000, 0x100, 0, 4));  // other texels in the same place
    s.set(TextureFormat::I8, 16, 8, 0x3000);
    lies_at(0x100, 0);
    CHECK(c.find(s) != loaded && c.texels == decode(TextureFormat::I8, 16, 8, Bytes(0x80)));
    lies_at(0x7FFF, 0);
    CHECK(c.find(s) == gx::TextureCache::kNone && c.why.ends_with("not in texture memory"));
    lies_at(0, 0);
    s.r.write_bp(0x8C, 0);

    // numbers come back, but not at once
    std::vector<uint32_t> last(gx::WordPool::kKeep, ~0u);
    s.set(TextureFormat::I8, 8, 4, 0x5000);
    uint32_t highest = 0;
    for (uint32_t i = 0; i < 1000; ++i) {
        c.frame();
        c.mem[0x5000] = uint8_t(i);
        c.mem[0x5001] = uint8_t(i >> 8);
        const uint32_t n = c.find(s);
        CHECK(std::find(last.begin(), last.end(), n) == last.end());
        last[i % last.size()] = n;
        highest = std::max(highest, n);
    }
    CHECK(highest < 40 && c.cache.size() == 1);

    // errors
    auto bad = [&](const char* what) { CHECK(c.find(s) == gx::TextureCache::kNone && c.why.find(what) != std::string::npos); };
    for (uint32_t f : {7u, 11u, 12u, 13u, 15u}) {
        s.set(TextureFormat(f), 8, 8, 0);
        bad("does not exist");
    }
    s.set(TextureFormat::I8, 8, 4, 0x20000 - 32);
    CHECK(c.find(s) != gx::TextureCache::kNone);
    s.set(TextureFormat::I8, 9, 4, 0x20000 - 32);
    bad("not in memory");
    s.set(TextureFormat::I8, 8, 4, 0x20000 - 32, 0, 1 << 5, 16 << 8);
    bad("not in memory");
    s.set(TextureFormat::RGBA8, 1024, 1024, 0x1FFFFFE0);
    bad("not in memory");
    s.set(TextureFormat::C4, 8, 8, 0, 3 << 10);
    bad("palette");
    s.set(TextureFormat::I8, 8, 4, 0);
    CHECK(!c.cache.load_palette(0x20000 - 32, 2 << 10) && c.cache.load_palette(0x20000 - 32, 1 << 10) && c.cache.load_palette(0x20000, 0));
}

void test_empty_cells() {
    std::mt19937 random(5);
    for (const auto& [w, h] : {std::pair{64u, 64u}, {100u, 64u}, {128u, 200u}, {512u, 512u}})
        for (int n = 0; n < 40; ++n) {
            Texels small(size_t(w) * h);
            for (int dots = n / 2; dots > 0; --dots) small[random() % small.size()] = 0xFF000000;
            if (n == 39) std::fill(small.begin(), small.end(), 0xFF000000);
            Texels wide = small;  // each drawn texel with the eight around it, across the edges, too
            for (uint32_t y = 0; y < h; ++y)
                for (uint32_t x = 0; x < w; ++x)
                    for (uint32_t i = 0; i < 9 && small[size_t(y) * w + x]; ++i) wide[size_t((y + h + i / 3 - 1) % h) * w + (x + w + i % 3 - 1) % w] = 0xFF000000;
            const auto a = gx::EmptyCells::of(small.data(), w, h, true), b = gx::EmptyCells::of(wide.data(), w, h);
            CHECK(a.width == b.width && a.height == b.height && std::equal(a.empty, a.empty + gx::EmptyCells::kRows, b.empty));
        }
}
