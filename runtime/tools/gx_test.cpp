// SPDX-License-Identifier: MPL-2.0
// Tests of the command stream reader (runtime/src/gx) with small streams made here: cmake --build ... --target gx_test
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "fifo_recording.h"
#include "gx/parser.h"
#include "gx/ring.h"
#include "gx_test.h"

namespace {

// writes down everything it is told, and reads every byte it is given
struct Record : gx::Output {
    std::string log;
    static uint32_t sum(const uint8_t* p, size_t n) {
        uint32_t s = 1;
        for (size_t i = 0; i < n; ++i) s = s * 31 + p[i];
        return s;
    }
    void add(const char* name, std::initializer_list<uint64_t> values) {
        log += name;
        for (uint64_t v : values) log += ' ' + std::to_string(v);
        log += '\n';
    }
    void draw(const gx::Registers& r, const gx::Draw& d) override {
        uint64_t revisions = 0;
        for (size_t g = 0; g < size_t(gx::Group::Count); ++g) revisions += r.revision(gx::Group(g));
        add("draw", {uint64_t(d.primitive), d.format, d.count, d.vertex_size, sum(d.vertices, size_t(d.count) * d.vertex_size), d.list ? d.list->address : 0, d.list_offset, revisions});
    }
    void action(const gx::Registers&, uint8_t reg, uint32_t value, uint64_t position) override { add("action", {reg, value, position}); }
    void list_begin(const gx::Registers&, const gx::List& l) override { add("list", {l.address, l.size, sum(l.data, l.size)}); }
    void list_end(const gx::Registers&, const gx::List& l) override { add("end", {l.address}); }
    void vertex_cache_invalidated() override { add("vertices", {}); }
};

struct Result {
    std::string log, error;
    uint64_t position, unfinished;
    gx::Counts counts;
    bool operator==(const Result& o) const {
        return log == o.log && error == o.error && position == o.position && (!error.empty() || unfinished == o.unfinished) && !std::memcmp(&counts, &o.counts, sizeof counts);
    }
};

// Each piece in a block of memory of exactly its size, so that the address sanitizer sees a read outside it.
Result parse(const gx::Memory& memory, const Bytes& s, const std::function<size_t()>& piece) {
    Record out;
    gx::Parser p(memory, out);
    for (size_t at = 0; at < s.size();) {
        const size_t n = std::min(std::max<size_t>(piece(), 1), s.size() - at);
        const std::unique_ptr<uint8_t[]> b(new uint8_t[n]);
        std::memcpy(b.get(), s.data() + at, n);
        if (!p.feed(b.get(), n)) break;
        at += n;
    }
    if (!p.error().empty()) CHECK(!p.feed(s.data(), 1));
    return {out.log, p.error(), p.position(), p.unfinished(), p.counts()};
}
Result parse(const gx::Memory& memory, const Bytes& s) {
    return parse(memory, s, [&] { return s.size(); });
}

constexpr uint32_t kFloats3 = 1 | 4 << 1;                  // position: three floats
constexpr uint32_t kPositionAndColor = 1 << 9 | 1 << 13;  // both in the stream
constexpr uint32_t kColor8888 = 5 << 14;

// a little of everything; `mem` gets the display lists and arrays
Stream sample(Bytes& mem) {
    mem.assign(0x4000, 0);
    for (size_t i = 0; i < 0x800; ++i) mem[i] = uint8_t(i * 13);
    Stream s;
    s.cp(gx::cp::kVertexParts0, kPositionAndColor).cp(gx::cp::kFormatA, kFloats3 | kColor8888);
    s.cp(gx::cp::kFormatA + 1, 0).bp(gx::bp::kGenMode, 0x10).bp(gx::bp::kMask, 0xFF).bp(gx::bp::kGenMode, 0xABCD42);
    s.xf(0, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}).u8(0).u8(0).u8(0x48);
    s.draw(0x80, 4, 4 * 16).draw(0x90, 0, 0);
    s.cp(gx::cp::kArrayBase + 12, 0x80000100).cp(gx::cp::kArrayStride + 12, 48).xf_indexed(0, 3, 0x20, 12);
    s.cp(gx::cp::kVertexParts0, 2 << 9 | 1 << 0).draw(0xB9, 5, 5 * 2);
    s.cp(gx::cp::kVertexParts0, 1 << 9).draw(0xA9, 2, 2 * 2);
    s.cp(gx::cp::kFormatA + 1, 1);
    // the list draws with format 0 (16 bytes with colour) and format 1 (3 bytes without), so it brings its own parts
    Stream inner;
    inner.cp(gx::cp::kVertexParts0, kPositionAndColor).draw(0x98, 4, 4 * 16).cp(gx::cp::kVertexParts0, 1 << 9).draw(0xA1, 3, 3 * 3).bp(gx::bp::kToken, 0x77);
    while (inner.size() % 32) inner.u8(0);
    std::copy(inner.begin(), inner.end(), mem.begin() + 0x1000);
    s.call(0x80001000, uint32_t(inner.size())).call(0x00001000, uint32_t(inner.size())).call(0x80001000, 0);
    s.bp(gx::bp::kCopy, 0x4000).bp(gx::bp::kDrawDone, 2).u8(0).u8(0).u8(0);
    return s;
}

gx::Memory view(const Bytes& mem) { return {mem.data(), uint32_t(mem.size()), nullptr, 0}; }

void test_registers() {
    using gx::Group;
    gx::Registers r;
    r.write_bp(gx::bp::kGenMode, 0xFF123456);
    CHECK(r.bp(gx::bp::kGenMode) == 0x123456 && r.revision(Group::GenMode) == 1);
    r.write_bp(gx::bp::kGenMode, 0x123456);
    CHECK(r.revision(Group::GenMode) == 1);
    r.write_bp(gx::bp::kMask, 0x00FF00);
    CHECK(r.write_bp(gx::bp::kGenMode, 0xABCDEF) == 0x12CD56);  // only the bits of the mask
    CHECK(r.write_bp(gx::bp::kGenMode, 0xABCDEF) == 0xABCDEF);  // and only once
    r.write_bp(0xE2, 0x000123);
    r.write_bp(0xE2, 0x800456);
    CHECK(r.tev_color(2) == 0x000123 && r.tev_constant(2) == 0x800456 && r.revision(Group::TevColors) == 2);
    r.write_bp(0xE2, 0x000123);
    CHECK(r.revision(Group::TevColors) == 2);
    // textures 0 and 7
    for (unsigned k = 0; k < 7; ++k) {
        r.write_bp(uint8_t(0x80 + 4 * k), 100 + k);
        r.write_bp(uint8_t(0xA3 + 4 * k), 200 + k);
        CHECK(r.texture(0, k) == 100 + k && r.texture(7, k) == 200 + k);
    }
    CHECK(r.revision(Group::Texture0) == 7 && r.revision(Group::Texture7) == 7 && r.revision(Group::Texture3) == 0);
    // vertex formats
    CHECK(r.vertex_size(0) == 0);
    r.write_cp(0x5F, 0x1FF | 1 << 9 | 1 << 11 | 1 << 13 | 1 << 15);
    CHECK(r.cp(gx::cp::kVertexParts0) != 0);  // 0x50 to 0x5F are one register
    r.write_cp(0x60, 0x5555);
    CHECK(r.vertex_size(0) == 9 + 2 + 3 + 2 + 2 + 8);
    r.write_cp(0x7A, 1 | 4 << 1 | 1 << 9 | 4 << 10 | 5 << 14 | 5 << 18 | 9u << 21);  // format 2 at its second address
    r.write_cp(0x82, 9 | 9 << 9 | 9 << 18 | 9u << 27);
    r.write_cp(0x92, 9 << 5 | 9 << 14 | 9 << 23);
    CHECK(r.vertex_size(2) == 9 + 12 + 36 + 4 + 4 + 8 * 8);  // the largest vertex there is
    CHECK(r.revision(Group::VertexFormat2) == 3 && r.revision(Group::VertexFormat0) == 0);
    r.write_cp(0x92, 9 << 5 | 9 << 14 | 15 << 23);
    CHECK(r.vertex_size(2) == -1);
    r.write_cp(0x60, 0xBFFF);  // the coordinate of the unknown kind comes as an index of 8 bits, the others 16
    CHECK(r.vertex_size(2) == 9 + 12 + 36 + 4 + 4 + 7 * 2 + 1);
    r.write_cp(0x50, 3 << 11);
    r.write_cp(0x60, 0);
    CHECK(r.vertex_size(2) == 2);
    r.write_cp(0x72, 1 << 9 | 1u << 31);  // one index each for normal, tangent, binormal
    CHECK(r.vertex_size(2) == 6);
    // XF
    const uint32_t v[4] = {1, 2, 3, 4};
    r.write_xf(gx::xf::kEnd - 2, v, 4);
    CHECK(r.xf(gx::xf::kEnd - 1) == 2 && r.xf(gx::xf::kEnd) == 0);
    r.write_xf(0xFFFF, v, 4);
    r.write_xf(gx::xf::kMatrixIndex1, v, 3);  // across two groups
    CHECK(r.revision(Group::MatrixIndex) == 1 && r.revision(Group::Viewport) == 1);
}

void test_parser() {
    Bytes mem;
    const Stream s = sample(mem);
    const Result whole = parse(view(mem), s);
    CHECK(whole.error.empty() && whole.unfinished == 0 && whole.position == s.size());
    CHECK(whole.counts.draws == 8 && whole.counts.vertices == 4 + 5 + 2 + 2 * (4 + 3) && whole.counts.lists == 3);
    CHECK(whole.counts.bp == 5 + 2 && whole.counts.xf == 2);
    const std::string token = "action " + std::to_string(int(gx::bp::kToken)) + " 119 ";
    CHECK(whole.log.find(token) != std::string::npos);
    CHECK(whole.log.find("action 69 2 " + std::to_string(s.size() - 3) + "\n") != std::string::npos);

    std::mt19937 rng(1);
    for (size_t n = 1; n < s.size(); ++n) CHECK(parse(view(mem), s, [&] { return n; }) == whole);
    for (int i = 0; i < 2000; ++i) CHECK(parse(view(mem), s, [&] { return rng() % (1u << rng() % 9); }) == whole);
    // what is drawn in addition leaves the registers as they were
    {
        Record out;
        gx::Parser p(view(mem), out);
        Stream before, added;
        before.bp(gx::bp::kGenMode, 0x123).cp(gx::cp::kVertexParts0, 1 << 9).xf(0, {5});
        added.u8(gx::kKeepRegisters).bp(gx::bp::kGenMode, 0x456).cp(gx::cp::kVertexParts0, 0).xf(0, {6});
        CHECK(p.feed(before.data(), before.size()) && p.feed(added.data(), added.size()) && p.registers().bp(gx::bp::kGenMode) == 0x456);
        const uint8_t back = gx::kRestoreRegisters;
        CHECK(p.feed(&back, 1) && p.registers().bp(gx::bp::kGenMode) == 0x123 && p.registers().cp(gx::cp::kVertexParts0) == 1 << 9 && p.registers().xf(0) == 5);
        CHECK(p.feed(&back, 1) && p.registers().bp(gx::bp::kGenMode) == 0x123);
    }
    // so does what the game draws between two pictures, and the bytes that were read before it come once more for nothing
    {
        Record out;
        gx::Parser p(view(mem), out);
        Stream begun, between;
        begun.bp(gx::bp::kGenMode, 0x123).xf(0, {5});
        between.u8(gx::kAside).bp(gx::bp::kGenMode, 0x456).xf(0, {6}).u8(gx::kAsideOver).u8(0).u8(gx::kAgain).u8(uint32_t(begun.size()));
        CHECK(p.feed(begun.data(), begun.size()) && p.feed(between.data(), between.size()) && !p.unfinished());
        CHECK(p.registers().bp(gx::bp::kGenMode) == 0x123 && p.registers().xf(0) == 5);
        p.registers().write_bp(gx::bp::kGenMode, 0x789);
        for (size_t i = 0; i < begun.size(); ++i) CHECK(p.feed(begun.data() + i, 1));
        CHECK(p.registers().bp(gx::bp::kGenMode) == 0x789);
        CHECK(p.feed(begun.data(), begun.size()) && p.registers().bp(gx::bp::kGenMode) == 0x123);
    }
    // the first part alone is a stream that is not finished yet
    for (size_t n = 0; n < s.size(); ++n) {
        const Result r = parse(view(mem), Bytes(s.begin(), s.begin() + long(n)));
        CHECK(r.error.empty() && r.position + r.unfinished == n && whole.log.starts_with(r.log));
    }
}

void test_errors() {
    Bytes mem(0x2000);
    std::mt19937 rng(2);
    auto put = [&](uint32_t at, const Bytes& b) { std::copy(b.begin(), b.end(), mem.begin() + at); };
    auto expect = [&](const Stream& s, const char* what) {
        const Result r = parse(view(mem), s);
        if (r.error.find(what) == std::string::npos) {
            std::fprintf(stderr, "expected \"%s\", got \"%s\"\n", what, r.error.c_str());
            std::exit(1);
        }
        for (int i = 0; i < 50; ++i) CHECK(parse(view(mem), s, [&] { return rng() % 7; }) == r);
    };
    for (int op = 1; op < 256; ++op) {
        if (op == 0x08 || op == 0x10 || op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38 || op == 0x40 || op == 0x44 || op == 0x48 || op == gx::kKeepRegisters || op == gx::kRestoreRegisters || op == gx::kSceneDrawn || op == gx::kAside || op == gx::kAsideOver || op == gx::kAgain || op == 0x61 || (op & 0xC0) == 0x80) continue;
        expect(Stream().bp(0, 1).u8(uint32_t(op)).u32(0).u32(0), "unknown command");
    }
    expect(Stream().bp(0, 1).u8(1), "(byte 5 of the stream)");
    expect(Stream().cp(0x50, 1 << 9).cp(0x73, 7 << 1).draw(0x83, 1, 9), "unknown kind");
    expect(Stream().call(0x80001FE0, 33), "not in memory");
    expect(Stream().call(0x90000000, 32), "not in memory");
    expect(Stream().call(0xFFFFFFFF, 0xFFFFFFFF), "not in memory");
    expect(Stream().call(0x00000000, 0xFFFFFFFF), "not in memory");
    expect(Stream().cp(0xAC, 0x1FF0).cp(0xBC, 4).xf_indexed(0, 0, 0, 5), "not in memory");
    expect(Stream().cp(0xAF, 0x80000000).cp(0xBF, 255).xf_indexed(3, 0xFFFF, 0, 16), "not in memory");
    CHECK(parse(view(mem), Stream().cp(0xAC, 0x1FF0).cp(0xBC, 4).xf_indexed(0, 0, 0, 4)).error.empty());
    CHECK(parse(view(mem), Stream().call(0x80001FE0, 32)).error.empty());
    put(0x100, Stream().call(0x200, 32));
    expect(Stream().call(0x100, 32), "called from a display list");
    // lists whose last command is cut off, at every length
    const Stream inner = Stream().cp(0x50, 1 << 9).xf(0, {1, 2, 3}).draw(0x80, 4, 8).bp(0, 1);
    put(0x400, inner);
    int cut = 0;
    for (uint32_t n = 0; n <= inner.size(); ++n) {
        const Result r = parse(view(mem), Stream().call(0x400, n));
        if (r.error.empty()) continue;
        ++cut;
        CHECK(r.error.find("ends inside command") != std::string::npos && r.position == 0);
    }
    CHECK(cut == int(inner.size()) - 4);
    put(0x600, Stream().bp(0, 1).u8(0xFF));
    expect(Stream().call(0x80000600, 32), "byte 5 of display list 0x80000600");
}

// damaged streams: any result is good, but always the same one, and nothing outside the memory is read
void test_damage() {
    std::mt19937 rng(3);
    Bytes mem;
    const Stream good = sample(mem);
    const Bytes good_mem = mem;
    int errors = 0;
    for (int i = 0; i < 20000; ++i) {
        Bytes s = good;
        mem = good_mem;
        for (unsigned k = 0; k <= rng() % 4; ++k) {
            Bytes& b = rng() % 3 ? s : mem;
            const size_t at = &b == &mem ? 0x1000 + rng() % 0x100 : rng() % s.size();
            b[at] = uint8_t(rng() % 4 ? b[at] ^ 1u << rng() % 8 : rng());
        }
        if (rng() % 8 == 0) {
            for (uint8_t& b : s) b = uint8_t(rng());
        }
        const Bytes exact(mem.begin(), mem.end());
        const Result whole = parse(view(exact), s);
        errors += !whole.error.empty();
        CHECK(parse(view(exact), s, [&] { return rng() % (1u << rng() % 8); }) == whole);
    }
    CHECK(errors > 1000);
}

void test_ring() {
    using Wait = gx::Ring::Wait;
    std::mt19937 rng(4);
    Bytes mem;
    const Stream once = sample(mem);
    Stream s;
    for (int i = 0; i < 40; ++i) s.insert(s.end(), once.begin(), once.end());
    const Result whole = parse(view(mem), s);
    for (size_t size : {size_t(16), size_t(64), size_t(4096), gx::Ring::kSize}) {
        for (int spin : {0, 50}) {
            Record out;
            gx::Parser p(view(mem), out);
            gx::Ring ring(size);
            ring.set_spin(uint32_t(spin));
            bool good = false;
            std::thread t([&] { good = ring.run(p); });
            for (size_t at = 0; at < s.size();) {
                const size_t n = std::min<size_t>(1 + rng() % 40, s.size() - at);
                ring.write(s.data() + at, n);
                at += n;
                if (rng() % 64 == 0) {
                    const uint64_t to = ring.position();
                    CHECK(to == at);
                    const Wait w = ring.wait(to);
                    CHECK(w == Wait::Done || w == Wait::Unfinished);
                    CHECK(ring.reached(to) == (w == Wait::Done));
                }
            }
            ring.finish();
            t.join();
            CHECK(good && out.log == whole.log && ring.wait(s.size()) == Wait::Done);
        }
    }
    {
        // The game changes a list as soon as the commands that use it were carried out.
        Bytes m(0x1000);
        struct Values : gx::Output {
            std::vector<uint32_t> seen;
            void action(const gx::Registers&, uint8_t, uint32_t value, uint64_t) override { seen.push_back(value); }
        } out;
        gx::Parser p(view(m), out);
        gx::Ring ring;
        ring.set_spin(50);  // so that the change comes as early as it can
        std::thread t([&] { ring.run(p); });
        for (uint32_t i = 0; i < 2000; ++i) {
            const Stream list = Stream().bp(gx::bp::kToken, i);
            std::copy(list.begin(), list.end(), m.begin());
            ring.write8(0x40);
            ring.write32(0x80000000);
            ring.write32(uint32_t(list.size()));
            CHECK(ring.wait(ring.position()) == Wait::Done);
        }
        ring.write8(0x61);
        ring.write16(0x4800);
        const uint64_t half = ring.position();
        CHECK(ring.wait(half) == Wait::Unfinished);
        ring.write16(7);
        CHECK(ring.wait(ring.position()) == Wait::Done);
        ring.write64(0);
        ring.finish();
        t.join();
        CHECK(!ring.stopped() && out.seen.size() == 2001 && out.seen.back() == 7);
        for (uint32_t i = 0; i < 2000; ++i) CHECK(out.seen[i] == i);
    }
    {
        // a bad stream, and a game thread that waits for room
        Record out;
        gx::Parser p(view(mem), out);
        gx::Ring ring(64);
        std::thread t([&] { CHECK(!ring.run(p)); });
        const Bytes bad(1000, 0xFF);
        ring.write(bad.data(), bad.size());
        CHECK(ring.wait(ring.position()) == Wait::Stopped);
        ring.write(bad.data(), bad.size());
        t.join();
        CHECK(ring.error().find("unknown command 0xFF") != std::string::npos);
        ring.stop("later");
        CHECK(ring.error().find("unknown command") != std::string::npos);
    }
    {
        // the stream ends in the middle of a command
        Record out;
        gx::Parser p(view(mem), out);
        gx::Ring ring;
        ring.write8(0x61);
        ring.finish();
        CHECK(!ring.run(p) && ring.error().find("ends inside a command") != std::string::npos);
    }
    {
        // stopped from outside while both threads sleep
        Record out;
        gx::Parser p(view(mem), out);
        gx::Ring full(16), empty(16);
        std::thread a([&] { const Bytes b(100); full.write(b.data(), b.size()); });
        std::thread b([&] { CHECK(!empty.run(p)); });
        std::thread c([&] { CHECK(empty.wait(1) == Wait::Stopped); });
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        full.stop("end");
        empty.stop("end");
        a.join();
        b.join();
        c.join();
        CHECK(empty.error() == "end");
    }
}

struct File : Bytes {
    size_t le32(uint32_t v) { for (int i = 0; i < 4; ++i) push_back(uint8_t(v >> 8 * i)); return size() - 4; }
    size_t le64(uint64_t v) { le32(uint32_t(v)); le32(uint32_t(v >> 32)); return size() - 8; }
    void set32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) (*this)[at + i] = uint8_t(v >> 8 * i); }
};

void test_recording() {
    // one frame: a token, a list written out in the stream, a draw done
    const Stream list = Stream().bp(gx::bp::kGenMode, 5).draw(0x80, 0, 0);
    Stream s;
    s.bp(gx::bp::kToken, 1);
    const uint32_t list_at = uint32_t(s.size());
    s.insert(s.end(), list.begin(), list.end());
    const uint32_t after = uint32_t(s.size());
    s.xf_indexed(0, 0, 4, 2).bp(gx::bp::kDrawDone, 2);
    const Bytes data = Stream().u32(0x1234).u32(0x5678);

    File f;
    f.le32(0x0D01F1F0), f.le32(6), f.le32(1);
    size_t places[4];
    const uint32_t sizes[4] = {256, 256, 4096, 88};
    for (int i = 0; i < 4; ++i) places[i] = f.le64(0), f.le32(sizes[i]);
    const size_t frames = f.le64(0);
    f.le32(1), f.le32(1);
    const size_t tmem = f.le64(0);
    f.le32(16), f.le32(0x1000), f.le32(0x1000);
    f.resize(128);
    for (int i = 0; i < 4; ++i) {
        f.set32(places[i], uint32_t(f.size()));
        for (uint32_t k = 0; k < sizes[i]; ++k) f.le32(i == 0 && k == 0xE1 ? 0x800009 : i == 1 && k == 0xAC ? 0x90000010 : k);
    }
    f.set32(tmem, uint32_t(f.size()));
    f.resize(f.size() + 16, 0xEE);
    const uint32_t s_at = uint32_t(f.size());
    f.insert(f.end(), s.begin(), s.end());
    const uint32_t data_at = uint32_t(f.size());
    f.insert(f.end(), data.begin(), data.end());
    const uint32_t update_at = uint32_t(f.size());
    f.le32(after), f.le32(0x10000010), f.le64(data_at), f.le32(uint32_t(data.size())), f.le32(2);
    f.set32(frames, uint32_t(f.size()));
    f.le64(s_at), f.le32(uint32_t(s.size())), f.le32(0), f.le32(0), f.le64(update_at), f.le32(1);
    f.resize(f.size() + 32);

    auto play = [](const FifoRecording& r, Record& out) {
        RecordedMemory m(r.mem1_size(), r.mem2_size());
        gx::Parser p(m.view(), out);
        r.set_registers(p.registers());
        CHECK(p.registers().tev_constant(1) == 0x800009 && p.registers().xf(0x1001) == 1 && p.registers().cp(0x70) == 0x70);
        for (const FifoRecording::Frame& frame : r.frames())
            r.play(frame, [&](uint32_t a, std::span<const uint8_t> d) { m.write(a, d); }, [&](std::span<const uint8_t> d) { CHECK(p.feed(d.data(), d.size())); });
        CHECK(p.registers().xf(4) == 0x1234 && p.registers().xf(5) == 0x5678);
        return p.counts();
    };
    FifoRecording r{Bytes(f)};
    CHECK(r.texture_memory().size() == 16 && r.texture_memory()[0] == 0xEE);
    Record inlined, called;
    CHECK(play(r, inlined).lists == 0);
    const std::string begin = "0 " + std::to_string(list_at) + " 80000040 " + std::to_string(list.size()) + " B\n";
    const std::string end = "0 " + std::to_string(after) + " 80000040 " + std::to_string(list.size()) + " E\n";
    r.load_lists(begin + end);
    const gx::Counts c = play(r, called);
    CHECK(c.lists == 1 && c.bp == 3 && c.draws == 1 && c.xf == 1);
    CHECK(called.log.find("list 2147483712 ") != std::string::npos);

    // the same change as that of a texture comes at the start of the frame, unless its place was changed before
    CHECK(r.frames()[0].updates[0].at == after);
    File t = f;
    t[update_at + 20] = 1;
    CHECK(FifoRecording(Bytes(t)).frames()[0].updates[0].at == 0);
    const size_t head = t.size() - 64;  // the frame's entry
    t.set32(head + 20, uint32_t(t.size()));
    t.set32(head + 28, 2);
    for (int i = 0; i < 2; ++i) t.insert(t.end(), t.begin() + update_at, t.begin() + update_at + 24);
    const FifoRecording twice{Bytes(t)};
    CHECK(twice.frames()[0].updates[0].at == 0 && twice.frames()[0].updates[1].at == after);

    auto throws = [](auto what) {
        try {
            what();
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    for (const std::string& text : {begin, end, begin + begin + end, std::string("1 0 0 0 B\n"), std::string("x\n"), begin + end + begin + end})
        CHECK(throws([&] { FifoRecording(Bytes(f)).load_lists(text); }));
    // cut off anywhere before the unused end of the last frame's entry
    for (size_t n = 0; n < f.size(); n += n < 200 || n + 300 > f.size() ? 1 : 97) CHECK(throws([&] { FifoRecording(Bytes(f.begin(), f.begin() + long(n))); }));
    // damaged numbers: refused, or a recording whose parts can all be read
    std::mt19937 rng(5);
    for (int i = 0; i < 3000; ++i) {
        Bytes d = f;
        const size_t at = rng() % 2 ? rng() % 128 : f.size() - 1 - rng() % 88;
        d[at] = uint8_t(rng());
        throws([&] {
            const FifoRecording x(std::move(d));
            for (const FifoRecording::Frame& frame : x.frames())
                x.play(frame, [](uint32_t, std::span<const uint8_t> b) { Record::sum(b.data(), b.size()); }, [](std::span<const uint8_t> b) { Record::sum(b.data(), b.size()); });
        });
    }
}

}  // namespace

int main() {
    const struct { const char* name; void (*run)(); } tests[] = {
        {"registers", test_registers}, {"parser", test_parser}, {"errors", test_errors}, {"damage", test_damage}, {"ring", test_ring}, {"recording", test_recording},
        {"memory", test_memory_watch}, {"vertices", test_vertices}, {"vertex cache", test_vertex_cache}, {"frames", test_frames}, {"lists beside the picture", test_lists_beside_the_picture}, {"textures beside the picture", test_textures_beside_the_picture}, {"frames from the ring", test_frames_from_ring}, {"memory that is written meanwhile", test_written_memory}, {"damaged frames", test_damaged_frames}, {"bounding box", test_bounding_box}, {"ways of the objects", test_moves}, {"copies", test_copies}, {"large layers", test_layers},
        {"texture formats", test_texture_formats}, {"texture names", test_texture_names}, {"texture cache", test_texture_cache}, {"empty cells", test_empty_cells}};
    for (const auto& t : tests) {
        t.run();
        std::printf("%s: ok\n", t.name);
        std::fflush(stdout);
    }
}
