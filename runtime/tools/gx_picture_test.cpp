// SPDX-License-Identifier: MPL-2.0
// Tests of the pictures that the renderer (runtime/src/vk) draws, with small command streams made here: no game and no
// window. What was drawn is read back as the game does it, with copies to textures. Any Vulkan driver will do, a
// software one, too. The argument is the form of the depth: 24, 24s or float.
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "fifo_recording.h"
#include "gx/frame_builder.h"
#include "gx_test.h"
#include "gx/hash.h"
#include "platform.h"
#include "recomp_table.h"
#include "redraw/pictures.h"
#include "runtime.h"
#include "vk/gx_renderer.h"
#include "vk/still_picture.h"
#include "vk/vk_window.h"
#include "without_window.h"

// there is no code of the game, which crash reports would look up
const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;

namespace {
int g_short_way = 0;  // by how much a colour may differ because it is not rounded on the way

using namespace gx;

constexpr uint32_t kSize = 64;  // of the drawn part of the picture memory
constexpr uint32_t kFarthest = 0xFFFFFF;
constexpr uint32_t kTestWrite = 0x17, kNearerWrite = 0x13, kAlwaysWrite = 0x1F;  // depth modes: nearer or equal, only nearer
constexpr uint32_t kPlainBlend = 0x18;                                           // writes colour and alpha
constexpr uint32_t kRed = 0xFF0000FF, kGreen = 0x00FF00FF, kBlack = 0x000000FF;

struct Commands : Stream {
    Commands() {
        const uint32_t one = word(1);
        xf(xf::kMatrices, {one, 0, 0, 0, 0, one, 0, 0, 0, 0, one, 0});
        xf(xf::kProjection, {word(2.0f / kSize), word(-1), word(-2.0f / kSize), word(1), word(1), 0, 1});  // positions are pixels, and depth from -1 to 0
        xf(xf::kColorCount, {1}).xf(xf::kColorControl, {1}).xf(xf::kAlphaControl, {1}).xf(xf::kTexGen, {5 << 7});
        cp(cp::kVertexParts0, 1 << 9 | 1 << 13).cp(cp::kVertexParts1, 1);
        cp(cp::kFormatA, 1u << 30 | 1 | 4 << 1 | 1 << 13 | 5 << 14 | 1 << 21 | 4 << 22);
        bp(bp::kScissorBottomRight, (kSize - 1) << 12 | (kSize - 1));
        bp(bp::kTevSwapAndConstants, 4).bp(bp::kTevSwapAndConstants + 1, 14);
        bp(bp::kTexCoordScale, kSize - 1).bp(bp::kTexCoordScale + 1, kSize - 1);
        bp(bp::kCopyFilter, 21 << 12 | 22 << 18).bp(bp::kCopyFilter + 1, 21);
        bp(bp::kAlphaTest, 0x3F0000).bp(bp::kBlendMode, kPlainBlend).bp(bp::kDepthMode, 0);
        vertex_colors();
    }
    static uint32_t word(float f) {
        uint32_t w;
        std::memcpy(&w, &f, 4);
        return w;
    }
    void vertex_colors() { xf(xf::kTexGenCount, {0}).bp(bp::kTevOrder, 0).bp(bp::kTevColorIn, 0x08FFFA).bp(bp::kTevColorIn + 1, 0x08FFD0); }
    void texture(uint32_t address) {  // RGBA8, without a filter
        xf(xf::kTexGenCount, {1}).bp(bp::kTevOrder, 0x40 | 7 << 7).bp(bp::kTevColorIn, 0x08FFF8).bp(bp::kTevColorIn + 1, 0x08FFC0);
        bp(bp::kTexture, 0).bp(bp::kTexture + 4, 0).bp(bp::kTexture + 8, (kSize - 1) | (kSize - 1) << 10 | 6 << 20).bp(bp::kTexture + 20, address >> 5);
    }
    // the colour is red, green, blue, alpha from the highest byte on
    void quad(uint32_t x, uint32_t y, uint32_t w, uint32_t h, float depth, uint32_t color) {
        // the viewport alone gives the depth: between whole ones, too
        viewport(0, depth);
        corners(x, y, w, h, 0, 0, color);
    }
    // the depth of the left and the right side
    void slope(uint32_t x, uint32_t y, uint32_t w, uint32_t h, double left, double right, uint32_t color) {
        viewport(kFarthest, kFarthest);
        corners(x, y, w, h, float(left / kFarthest - 1), float(right / kFarthest - 1), color);
    }
    // A part of a step needs the finest numbers: near 0 they are the viewport's in one half, the corners' in the other.
    void flat(uint32_t x, uint32_t y, uint32_t w, uint32_t h, double depth, uint32_t color) {
        if (depth > kFarthest / 2) slope(x, y, w, h, depth, depth, color);
        else quad(x, y, w, h, float(depth), color);
    }
    void viewport(float depth_range, float farthest) { xf(xf::kViewport, {word(kSize / 2), word(-float(kSize) / 2), word(depth_range), word(kSize / 2), word(kSize / 2), word(farthest)}); }
    void corners(uint32_t x, uint32_t y, uint32_t w, uint32_t h, float z_left, float z_right, uint32_t color) {
        u8(0x80).u16(4);
        for (const auto& [right, down] : {std::pair{0u, 0u}, {1u, 0u}, {1u, 1u}, {0u, 1u}}) {
            u32(word(float(x + right * w))).u32(word(float(y + down * h))).u32(word(right ? z_right : z_left)).u32(color);
            u32(word(float(right))).u32(word(float(down)));
        }
    }
    // `options`: bits of the copy register
    void copy(uint32_t address, uint32_t options = 0, bool depth = false) {
        const uint32_t size = options & 0x200 ? kSize / 2 : kSize;
        bp(bp::kPixelFormat, depth ? 3 : 0);
        bp(bp::kCopyTopLeft, 0).bp(bp::kCopySize, (kSize - 1) | (kSize - 1) << 10).bp(bp::kCopyAddress, address >> 5).bp(bp::kCopyStride, size * 16 >> 5);
        bp(bp::kCopy, 6 << 4 | options).bp(bp::kPixelFormat, 0);
    }
    void clear(uint32_t depth) {
        bp(bp::kDepthMode, kAlwaysWrite).bp(bp::kBlendMode, kPlainBlend);
        bp(bp::kClearAlphaRed, 0xFF00).bp(bp::kClearGreenBlue, 0).bp(bp::kClearDepth, depth);
        copy(0x40000, 0x800);
    }
};

[[noreturn]] void failed(const std::string& what) {
    std::fprintf(stderr, "failed: %s\n", what.c_str());
    std::fflush(nullptr);
    end_process(1);  // as the app ends: the threads of the graphics code have no end
}

class Console {
public:
    explicit Console(gfx::GxPipelines::Shaders shaders)
        : memory_(0x100000, 0), builder_(memory_.view(), [this](Frame& f) {
              renderer_.draw(f, builder_.pipelines(), builder_.vertex_cache().words(), options_);
              last_ = f;
          }), parser_(memory_.view(), builder_) {
        options_.shaders = shaders;
        builder_.set_copy_writer([this](const Copies::Made& c) {
            const uint8_t* bytes = renderer_.copy_bytes(c.number);
            for (uint32_t y = 0; y < c.shape.rows; ++y) memory_.write(c.shape.address + y * c.shape.stride, {bytes + size_t(y) * c.shape.row_bytes, c.shape.row_bytes});
        });
    }
    gfx::GxRenderer::Options& options() { return options_; }
    void end_frame() { builder_.cpu_will_read(0, 0x100000); }
    void keep() { renderer_.keep(last_); }
    void draw_again() { renderer_.draw_again(last_, builder_.pipelines(), builder_.vertex_cache().words(), options_); }
    void bring_back() { renderer_.bring_back(); }
    void show() { renderer_.show(); }
    // of the copies of the last frame, as the renderer has them
    std::vector<uint8_t> copies() {
        std::vector<uint8_t> all;
        for (const Copy& copy : last_.copies) {
            const CopyShape shape(copy);
            const uint8_t* bytes = renderer_.copy_bytes(copy.texture);
            all.insert(all.end(), bytes, bytes + size_t(shape.rows) * shape.row_bytes);
        }
        return all;
    }
    void run(const Stream& s) {
        if (!parser_.feed(s.data(), s.size())) failed(parser_.error());
    }
    void fill(uint32_t address, uint32_t size, uint8_t with) {
        const std::vector<uint8_t> bytes(size, with);
        memory_.write(address, bytes);
    }
    // The texel of a copy, as the game would read it from its memory; red, green, blue, alpha from the highest byte on.
    uint32_t texel(uint32_t address, uint32_t x, uint32_t y, uint32_t width = kSize) {
        builder_.cpu_will_read(address, width * width * 4);
        const uint8_t* block = memory_.view().at(address + (y / 4 * (width / 4) + x / 4) * 64, 64);
        const uint32_t n = (y % 4 * 4 + x % 4) * 2;
        return uint32_t(block[n + 1]) << 24 | uint32_t(block[32 + n]) << 16 | uint32_t(block[33 + n]) << 8 | block[n];
    }

private:
    RecordedMemory memory_;
    gfx::GxRenderer renderer_;
    gfx::GxRenderer::Options options_;
    Frame last_;
    FrameBuilder builder_;
    Parser parser_;
};

// The last frame once more, as "Find the best settings" does it: the same picture, and nothing of it is left behind.
void test_drawn_again(Console& c) {
    Commands empty, first, next;
    empty.clear(kFarthest);
    first.bp(bp::kDepthMode, kTestWrite);
    first.flat(4, 4, 40, 30, 2000, kRed);
    first.copy(0x10000);
    first.texture(0x10000);
    first.flat(20, 20, 40, 40, 1000, 0xFFFFFFFF);
    first.vertex_colors();
    first.copy(0x20000);
    first.copy(0x30000, 0, true);
    first.clear(kFarthest);  // as the game ends its pictures
    next.flat(0, 50, 60, 10, 3000, kGreen);
    next.copy(0x20000);
    auto run = [&](bool again) {
        c.run(empty);
        c.end_frame();
        c.run(first);
        c.end_frame();
        const std::vector<uint8_t> before = c.copies();
        if (again) {
            c.keep();
            for (const float scale : {1.0f, 2.0f, 1.0f}) {
                c.options().scale_x = c.options().scale_y = scale;
                for (int i = 0; i < 3; ++i) c.draw_again();
                if (scale == 1 && c.copies() != before) failed("drawn again: another picture");
            }
            c.bring_back();
            if (c.copies() != before) failed("drawn again: not as before");
        }
        c.run(next);
        c.end_frame();
        return c.copies();
    };
    if (run(false) != run(true)) failed("drawn again: the next picture is another one");
}

// Each picture that is shown is the one just drawn, also after the one before was put away and drawn again.
void test_shown(Console& c) {
    const std::string file = config::code_dir + "-shown.png";
    const auto draw = [&](uint32_t color) {
        Commands s;
        s.clear(kFarthest);
        s.bp(bp::kDepthMode, kTestWrite);
        s.flat(4, 4, 40, 30, 2000, color);
        s.copy(0x50000, 0x4000);
        c.run(s);
        c.end_frame();
        c.show();
    };
    const auto shown = [&] {
        gfx::dump_texture(gfx::R.tv.img, file.c_str(), false, false, nullptr);
        std::ifstream f(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    c.options().copy_filter = true;  // without it the picture memory itself is shown
    std::vector<std::string> plain, again;
    for (auto* pictures : {&plain, &again}) {
        draw(kRed);
        if (pictures == &again) {
            gfx::still_picture::begin();
            c.keep();
            for (int i = 0; i < 3; ++i) c.draw_again(), c.show();
            c.bring_back();
            gfx::still_picture::end();
        }
        pictures->push_back(shown());
        for (const uint32_t color : {kGreen, 0xFFFFFFFFu, kRed}) draw(color), pictures->push_back(shown());
    }
    c.options().copy_filter = false;
    std::filesystem::remove(file);
    if (plain[0].empty() || plain[0] == plain[1] || plain[1] == plain[2] || plain[0] != plain[3]) failed("shown: not the picture just drawn");
    if (plain != again) failed("shown: another picture after one was drawn again");
}

void check_color(const std::string& what, uint32_t is, uint32_t wanted, int tolerance = 0) {
    for (int shift = 0; shift < 32; shift += 8) {
        if (std::abs(int(is >> shift & 255) - int(wanted >> shift & 255)) <= tolerance + g_short_way) continue;
        char text[40];
        std::snprintf(text, sizeof text, ": %08x instead of %08x", is, wanted);
        failed(what + text);
    }
}

// Two surfaces on each other. The console has whole depths only, so a part of a step makes no difference.
void test_depth_compare(Console& c) {
    const struct { double first, second; uint32_t mode; bool seen; } cases[] = {
        {1000, 1000, kTestWrite, true},       {1000, 1000.25, kTestWrite, true},   {1000, 999.75, kTestWrite, true},
        {1000, 1001, kTestWrite, false},      {1000, 999, kTestWrite, true},        {1000, 1000, kNearerWrite, false},
        {1000, 999.75, kNearerWrite, false}, {1000, 1000.25, kNearerWrite, false}, {1000, 999, kNearerWrite, true},
        {3000000, 3000000.25, kTestWrite, true}, {3000000, 2999999.75, kNearerWrite, false}, {3000000, 3000001, kTestWrite, false},
        {12000000, 12000000, kTestWrite, true}, {12000000, 12000001, kTestWrite, false}, {12000000, 11999999, kNearerWrite, true},
        {16000000, 16000000.25, kTestWrite, true}, {16000000, 15999999.75, kNearerWrite, false}, {16000000, 16000001, kTestWrite, false},
        {kFarthest, kFarthest, kNearerWrite, false}, {0, 0, kTestWrite, true}, {0, 1, kTestWrite, false}, {1, 0, kNearerWrite, true},
    };
    // plain draws, and draws whose alpha test may drop a pixel
    for (const uint32_t alpha_test : {0x3F0000u, 0x260000u}) {
        Commands s;
        s.clear(kFarthest);
        s.bp(bp::kAlphaTest, alpha_test);
        uint32_t n = 0;
        for (const auto& t : cases) {
            const uint32_t x = n % 8 * 8, y = n / 8 * 8;
            s.bp(bp::kDepthMode, kAlwaysWrite);
            s.flat(x, y, 8, 8, t.first, kRed);
            s.bp(bp::kDepthMode, t.mode);
            s.flat(x, y, 8, 8, t.second, kGreen);
            ++n;
        }
        s.copy(0x10000);
        c.run(s);
        n = 0;
        for (const auto& t : cases) {
            check_color("depth " + std::to_string(t.second) + " on " + std::to_string(t.first), c.texel(0x10000, n % 8 * 8 + 3, n / 8 * 8 + 3), t.seen ? kGreen : kRed);
            ++n;
        }
    }
}

// Surfaces in one plane whose corners are not the same: no pixel of one is nearer. Far away, where the numbers are fine
// enough for the parts of a step at the corners.
void test_same_plane(Console& c) {
    auto at = [](uint32_t x) { return 16770000 + 0.37 * x; };
    Commands s;
    s.clear(kFarthest);
    s.bp(bp::kDepthMode, kTestWrite);
    s.slope(0, 0, kSize, kSize, at(0), at(kSize), kRed);
    s.slope(5, 3, 50, 20, at(5), at(55), kGreen);
    s.bp(bp::kDepthMode, kNearerWrite);
    s.slope(5, 33, 50, 20, at(5), at(55), kGreen);
    s.copy(0x10000);
    c.run(s);
    for (uint32_t x = 5; x < 55; ++x) {
        check_color("same plane, nearer or equal, column " + std::to_string(x), c.texel(0x10000, x, 13), kGreen);
        check_color("same plane, nearer, column " + std::to_string(x), c.texel(0x10000, x, 43), kRed);
    }
}

// A pixel that the alpha test drops writes its depth only if the depth test comes first.
void test_dropped_pixels(Console& c) {
    for (const bool depth_first : {false, true}) {
        Commands s;
        s.clear(kFarthest);
        s.bp(bp::kDepthMode, kTestWrite).bp(bp::kAlphaTest, 0x260000).bp(bp::kPixelFormat, depth_first ? 0x40 : 0);
        s.quad(0, 0, kSize, kSize, 1000, kRed & ~0xFFu);
        s.bp(bp::kAlphaTest, 0x3F0000).bp(bp::kPixelFormat, 0);
        s.quad(0, 0, kSize, kSize, 2000, kGreen);
        s.copy(0x10000);
        c.run(s);
        check_color("behind a dropped pixel", c.texel(0x10000, 20, 20), depth_first ? kBlack : kGreen);
    }
}

// A shader reads 24 bits as a float, and a driver may be one step off there: llvmpipe multiplies with a rounded 1 / (2^24 - 1).
void check_depth(const char* what, uint32_t is, uint32_t wanted) {
    const uint32_t off = gfx::depth_picture().format != VK_FORMAT_D32_SFLOAT;
    if ((is & 255) == 255 && std::abs(int(is >> 8) - int(wanted)) <= int(off)) return;
    char text[60];
    std::snprintf(text, sizeof text, ": %08x instead of depth %06x", is, wanted);
    failed(what + std::string(text));
}

void test_depth_read_back(Console& c) {
    const uint32_t depths[] = {0, 1, 2, 999, 1000, 0x123456, 0x7FFFFF, 0x800000, 0x800001, 0xABCDEF, 0xFFFFFE, 0xFFFFFF};
    Commands s;
    s.clear(0x345679);
    s.bp(bp::kDepthMode, kAlwaysWrite);
    uint32_t x = 0;
    for (const uint32_t d : depths) s.quad(4 * x++, 0, 4, 32, float(d), kRed);
    s.copy(0x10000, 0, true);
    c.run(s);
    x = 0;
    for (const uint32_t d : depths) check_depth("depth that was drawn", c.texel(0x10000, 4 * x++ + 1, 5), d);
    check_depth("depth that was cleared", c.texel(0x10000, 9, 40), 0x345679);
}

// The depth in a texture counts only if the depth test comes after the texture.
void test_depth_texture(Console& c) {
    for (const bool depth_first : {false, true}) {
        Commands s;
        s.clear(kFarthest);
        s.quad(0, 0, kSize, kSize, 0, 0x9ABCDEFF);
        s.copy(0x20000);
        s.texture(0x20000);
        s.bp(bp::kDepthMode, kAlwaysWrite).bp(bp::kPixelFormat, depth_first ? 0x40 : 0).bp(bp::kDepthTexture, 2 | 2 << 2);
        s.quad(0, 0, kSize, kSize, 0xC00000, 0);
        s.bp(bp::kDepthTexture, 0);
        s.copy(0x10000, 0, true);
        c.run(s);
        check_depth("depth texture", c.texel(0x10000, 9, 9), depth_first ? 0xC00000 : 0x9ABCDE);
    }
}

void test_copy(Console& c) {
    Commands s;
    s.clear(kFarthest);
    s.quad(0, 0, 32, 32, 0, 0x102030FF);
    s.quad(32, 0, 32, 32, 0, 0xFE8001FF);
    s.quad(0, 32, 32, 32, 0, 0x0A0B0CFF);
    s.quad(16, 0, 1, 1, 0, 0x90A0B0FF);  // one of four pixels that become one
    s.copy(0x10000);
    s.copy(0x20000, 0x200);
    s.clear(kFarthest);
    // the copy again, its left half on the right
    s.texture(0x10000);
    s.quad(32, 0, kSize, kSize, 0, 0);
    s.copy(0x30000);
    c.run(s);
    const uint32_t mixed = 0x304050FF;
    check_color("copy, left", c.texel(0x10000, 31, 31), 0x102030FF);
    check_color("copy, right", c.texel(0x10000, 32, 31), 0xFE8001FF);
    check_color("copy, below", c.texel(0x10000, 31, 32), 0x0A0B0CFF);
    check_color("copy, cleared part", c.texel(0x10000, 32, 32), kBlack);
    check_color("small copy", c.texel(0x20000, 15, 15, kSize / 2), 0x102030FF);
    check_color("small copy, right", c.texel(0x20000, 16, 15, kSize / 2), 0xFE8001FF);
    check_color("small copy, mean", c.texel(0x20000, 8, 0, kSize / 2), mixed);
    check_color("copy that is drawn, outside", c.texel(0x30000, 31, 10), kBlack);
    check_color("copy that is drawn", c.texel(0x30000, 32, 31), 0x102030FF);
    check_color("copy that is drawn, one pixel", c.texel(0x30000, 48, 0), 0x90A0B0FF);
    check_color("copy that is drawn, below", c.texel(0x30000, 63, 32), 0x0A0B0CFF);
}

void test_blending(Console& c) {
    constexpr uint32_t kOn = kPlainBlend | 1;
    const struct { const char* name; uint32_t mode, wanted; } cases[] = {  // of 0x50A0C840 on 0xC8643220
        {"no blending", kPlainBlend, 0x50A0C8FF},
        {"alpha", kOn | 4 << 8 | 5 << 5, 0xAA7358FF},
        {"add", kOn | 1 << 8 | 1 << 5, 0xFFFFFAFF},
        {"add a share", kOn | 4 << 8 | 1 << 5, 0xDC8C64FF},
        {"multiply", kOn | 0 << 8 | 2 << 5, 0x3F3F27FF},
        {"subtract", kOn | 1 << 11, 0x780000FF},
        {"exclusive or", kPlainBlend | 2 | 6 << 12, 0x98C4FAFF},
        {"colour stays", 0, 0xC86432FF},
    };
    Commands s;
    s.clear(kFarthest);
    s.quad(0, 0, kSize, kSize, 0, 0xC8643220);
    uint32_t x = 0;
    for (const auto& t : cases) s.bp(bp::kBlendMode, t.mode), s.quad(8 * x++, 0, 8, 8, 0, 0x50A0C840);
    s.bp(bp::kBlendMode, kPlainBlend);
    s.copy(0x10000);
    c.run(s);
    x = 0;
    for (const auto& t : cases) check_color(t.name, c.texel(0x10000, 8 * x++ + 3, 3), t.wanted, 1);

    // OR on a graphics chip without logic operations
    Commands o;
    o.clear(kFarthest);
    o.quad(0, 0, 8, 8, 0, 0x50A000FF);
    o.bp(bp::kBlendMode, kPlainBlend | 2 | 7 << 12), o.quad(0, 0, 8, 8, 0, 0xFF00C8FF);
    o.bp(bp::kBlendMode, kPlainBlend), o.copy(0x10000);
    const VkBool32 has = std::exchange(gfx::R.features.logicOp, VK_FALSE);
    c.run(o);
    gfx::R.features.logicOp = has;
    check_color("or without logic operations", c.texel(0x10000, 3, 3), 0xFFA0C8FF, 1);
}

// A file with a redrawn picture for an empty texture: each of its levels has one colour, and the last two are the disc's.
constexpr uint32_t kLevelColors[] = {0xFF0000FF, 0x00FF00FF, 0x0000FFFF, 0xFFFFFFFF, 0xFFFF00FF};
constexpr uint32_t kSmaller = 2;
// The one for a texture whose bytes are all 1: every second pixel is a hole.
constexpr uint32_t kHoledColors[] = {0x804000FF, 0x008040FF, 0x400080FF, 0x808080FF, 0x408000FF};

void write_picture() {
    std::vector<uint8_t> levels, holed;
    const auto packing = gfx::R.features.textureCompressionBC ? redraw::Packing::BC7 : redraw::Packing::ASTC;
    for (uint32_t l = 0; l < std::size(kLevelColors); ++l) {
        const uint32_t side = kSize * redraw::kTimes >> l;
        redraw::pack(std::vector<uint32_t>(size_t(side) * side, __builtin_bswap32(kLevelColors[l])), int(side), int(side), packing, levels);
        std::vector<uint32_t> pixels(size_t(side) * side);
        for (uint32_t i = 0; i < pixels.size(); ++i) pixels[i] = (i % side + i / side) % 2 ? __builtin_bswap32(kHoledColors[l]) : 0;
        redraw::pack(pixels, int(side), int(side), packing, holed);
    }
    const std::vector<uint8_t> empty(kSize * kSize * 4), ones(kSize * kSize * 4, 1);
    const auto file = redraw::Pictures::make(config::pictures_file(), packing);
    if (!file || !file->add(gx::hash64(empty.data(), empty.size()), kSize, kSize, levels, kSmaller) || !file->add(gx::hash64(ones.data(), ones.size()), kSize, kSize, holed, kSmaller)) failed("can't write the pictures");
}

void test_redrawn(Console& c) {
    // the texture on a square with so many pixels: how large its picture is shown decides which level is seen
    auto shown = [&](uint32_t side) {
        Commands s;
        s.clear(kFarthest);
        s.texture(0x60000);
        s.bp(bp::kTexture, 1 << 4 | 2 << 5 | 1 << 7).bp(bp::kTexture + 4, kSmaller * 16 << 8);
        s.quad(0, 0, side, side, 0, 0);
        s.copy(0x10000);
        c.run(s);
        return c.texel(0x10000, 5, 5);
    };
    c.options().redrawn = false;
    check_color("redrawn pictures off", shown(kSize), kBlack);
    c.options().redrawn = true;
    for (int n = 0; n < 500 && shown(kSize) == kBlack; ++n) std::this_thread::sleep_for(std::chrono::milliseconds(10));  // it is read meanwhile
    for (uint32_t l = 0; l < std::size(kLevelColors); ++l) check_color("level " + std::to_string(l), shown(kSize * 4 >> l), kLevelColors[l], 2);
    c.options().redrawn = false;
    check_color("off again", shown(kSize), kBlack);
    c.options().redrawn = true;
}

// Layers that are drawn as one: pixels next to each other stop at different ones, and each still gets the right level.
void test_redrawn_layers(Console& c) {
    auto layers = [&](uint32_t side) {
        Commands s;
        s.clear(kFarthest);
        s.bp(bp::kDepthMode, 0).bp(bp::kAlphaTest, 7 << 19 | 4 << 16).xf(xf::kColorControl, {0}).xf(xf::kAlphaControl, {0});
        for (const uint32_t address : {0x60000u, 0x70000u}) {
            s.texture(address);
            s.bp(bp::kTexture, 1 << 4 | 1 << 7);
            s.quad(0, 0, side, side, 0, 0);
        }
        s.copy(0x10000);
        c.run(s);
        c.end_frame();
    };
    const gfx::GxRenderer::Options before = c.options();
    c.options().skip_empty = false;
    c.options().sample_place = 0.5f;
    c.fill(0x70000, kSize * kSize * 4, 1);
    for (const bool join : {false, true}) {
        c.options().join_layers = join;
        for (int n = 0; n < 500 && (layers(kSize), c.texel(0x10000, 5, 5) == kBlack || c.texel(0x10000, 6, 5) == kBlack); ++n) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        for (uint32_t l = 0; l < redraw::kLevels; ++l) {
            const uint64_t draws = gfx::R.drawCount;
            layers(kSize * 4 >> l);
            if (gfx::R.drawCount - draws != (join && c.options().shaders != gfx::GxPipelines::Shaders::General ? 1 : 2)) failed("redrawn layers: not as many draws as expected");
            for (uint32_t i = 0; i < 64; ++i)
                check_color("redrawn layers, level " + std::to_string(l) + (join ? ", joined" : ""), c.texel(0x10000, i % 8 + 4, i / 8 + 4), (i % 8 + i / 8) % 2 ? kHoledColors[l] : kLevelColors[l], 2);
        }
    }
    c.options() = before;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string form = argc == 2 ? argv[1] : "";
    using enum gfx::DepthForm;
    if (form != "24" && form != "24s" && form != "float") {
        std::fputs("gx_picture_test 24|24s|float\n", stderr);
        return 2;
    }
    setenv("SUPERPAPERFLIP_SHADER_CACHE", "0", 1);  // no files, and only the pipelines that are used here
    const gfx::DepthForm wanted = form == "24" ? Bits24 : form == "24s" ? Bits24Stencil : Float;
    gfx::choose_depth(wanted);
    gfx::init();
    config::code_dir = (std::filesystem::temp_directory_path() / ("gx_picture_test-" + form)).string();
    write_picture();
    if (gfx::depth_picture().format != (wanted == Bits24 ? VK_FORMAT_X8_D24_UNORM_PACK32 : wanted == Bits24Stencil ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT)) failed("this driver lacks that form of the depth");
    const struct { const char* name; void (*run)(Console&); } tests[] = {
        {"depth compare", test_depth_compare}, {"same plane", test_same_plane}, {"dropped pixels", test_dropped_pixels}, {"depth read back", test_depth_read_back}, {"depth texture", test_depth_texture},
        {"copy to a texture", test_copy}, {"blending", test_blending}, {"redrawn", test_redrawn}, {"redrawn layers", test_redrawn_layers}, {"drawn again", test_drawn_again}, {"shown", test_shown}};
    using enum gfx::GxPipelines::Shaders;
    for (const auto shaders : {General, Exact, Fast}) {
        Console c(shaders);
        g_short_way = shaders == Fast ? 1 : 0;
        for (const auto& t : tests) {
            t.run(c);
            std::printf("depth %s, %s shaders, %s: ok\n", form.c_str(), shaders == General ? "general" : shaders == Exact ? "exact" : "fast", t.name);
            std::fflush(stdout);
        }
    }
    redraw::Pictures::remove(config::pictures_file());
    end_process(0);
}
