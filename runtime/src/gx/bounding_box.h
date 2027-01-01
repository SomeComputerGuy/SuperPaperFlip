// SPDX-License-Identifier: MPL-2.0
// The chip's bounding box: the part of the picture that was drawn on since the game cleared it. The game measures its
// characters with it before it copies them to a texture.
//
// Worked out on the processor, at the console's size: the triangles as the chip cuts and fills them, with the alpha
// test and without the depth test. So it needs no answer from the device's graphics chip.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "gx/parser.h"
#include "gx/texture_cache.h"
#include "gx/vertices.h"

namespace gx {

class BoundingBox {
public:
    explicit BoundingBox(const Memory& memory);
    ~BoundingBox();

    // Called before a texture is read from memory: a copy of the picture may not have its bytes there yet.
    void set_bring(std::function<void(uint32_t address, uint32_t size)> bring) { bring_ = std::move(bring); }
    // To be called with every draw and every action of an Output.
    void draw(const Registers& r, const Draw& d);
    void action(const Registers& r, uint8_t reg, uint32_t value);

    // Pixels, all four inside. Nothing drawn: left > right.
    struct Box { uint16_t left, right, top, bottom; };
    Box box() const { return box_; }

    // For a save state. The texture memory is the same one that the FrameBuilder has.
    struct State { Box box; bool on; };
    State state() const { return {box_, on_}; }
    void set_state(const State& s) { box_ = s.box, on_ = s.on; }
    void load_state(const State& s, const std::vector<uint8_t>& palettes, const std::vector<uint8_t>& preloaded) {
        box_ = s.box, on_ = s.on;
        palettes_.set_data(palettes), preloaded_.set_data(preloaded);
    }

    // Draws whose box may be too large, since something in their alpha is not worked out here.
    uint32_t unsure() const { return unsure_; }

private:
    struct Corner {
        double x, y, z, w;
        double part[3];  // of the triangle's corners
    };
    struct Picture {
        uint32_t width, height;
        std::vector<uint32_t> texels;
        // the smallest and the largest value of each part in squares of kSquare texels, `across` in a row
        uint32_t across;
        std::vector<std::array<uint8_t, 4>> least, most;
    };
    enum class Answer : uint8_t { Unknown, None, All, Mixed };  // which pixels of a block pass the alpha test
    struct Shading;
    static void find_ranges(Picture& p);
    void triangle(const Registers& r, const uint32_t corners[3]);
    void fill(const Registers& r, const Corner* const t[3], const uint32_t corners[3]);
    bool passes(Shading& s, int px, int py);
    bool passes(const Shading& s);
    Answer block(Shading& s, int px, int py, int w, int h);
    void prepare(const Registers& r);
    const Picture* picture(const Registers& r, unsigned unit);
    void add(int x, int y);

    const Memory memory_;
    Box box_{1023, 0, 1023, 0};
    bool on_ = false;  // from the clearing to the end of the picture
    uint32_t unsure_ = 0;
    std::function<void(uint32_t, uint32_t)> bring_;
    Palettes palettes_;
    PreloadedTextures preloaded_;
    std::unordered_map<uint64_t, Picture> pictures_;
    size_t texels_ = 0;

    // of the draw that is worked on
    VertexReader reader_;
    std::vector<uint32_t> words_;
    std::vector<Corner> corners_;
    int scissor_[4];
    double viewport_[4];  // width, height, x, y
    bool alpha_tested_ = false, prepared_ = false, doubtful_ = false;
    uint32_t count_ = 0;
    std::vector<double> coords_[8];    // three for each vertex
    std::vector<double> colors_[2];    // four for each vertex
    std::unique_ptr<Shading> shading_;
    std::vector<Answer> blocks_[2];  // of the triangle: large ones, small ones
};

}  // namespace gx
