// SPDX-License-Identifier: MPL-2.0
// A finished frame as plain numbers: what a renderer copies into buffers, and the list of its draws.
//
// Each index is a vertex in the lower 16 bits, counted from the start of its object, and an object in the upper
// 16, counted from the first one of the draw call. A vertex shader that fetches its vertices finds them at
// objects[..].vertices; for a shader with vertex attributes there is copy_vertices().
#pragma once
#include <array>
#include <cstdint>
#include <vector>

#include "gx/copies.h"
#include "gx/texture_cache.h"
#include "gx/vertex_cache.h"
#include "gx/vertices.h"

namespace gx {

// ---- what the shaders read (all in steps of 32 bits)

// One draw command of the game.
struct Object {
    uint32_t vertices;  // first word of its vertices, see DrawCall::vertices_in_frame
    // Rows in Frame::rows: three of the position matrix and three of the normal matrix (kNone: no light needs it).
    // If a vertex names a matrix itself, that number is added; the normal matrix takes its lower five bits.
    uint32_t position;
    uint32_t normal;
    uint32_t unused;
    static constexpr uint32_t kNone = ~0u;
};

using Row = std::array<uint32_t, 4>;  // four floats

// Registers that are only numbers for the shaders. The same in a draw call, so that they can read it from a uniform block.
struct State {
    // First row of the matrix of each texture coordinate (a number in the vertex is added), and of the one after
    // it if the pipeline has kSecondMatrices. Object::kNone: not used.
    uint32_t coord_rows[8];
    uint32_t second_rows[8];
    uint32_t ambient[2], material[2];  // red in the highest byte
    // Pairs of registers as they are: red 0..10 and alpha 12..22, blue 0..10 and green 12..22, with sign.
    uint32_t tev_colors[8], tev_constants[8];
    uint32_t coord_scale[16];          // pairs of registers from bp::kTexCoordScale
    uint32_t alpha;                    // reference values of the alpha test in the two low bytes, destination alpha above
    uint32_t depth_bias;               // of a depth texture
    uint32_t fog, lights, indirect;    // in the tables of the frame, Object::kNone: not used
    uint32_t line_and_point_size;
};

struct Fog {
    uint32_t range[6], param[4], color, unused;  // registers from bp::kFogRange
};
struct Lights {
    uint32_t words[8][16];  // as in the XF memory
};
struct Indirect {
    uint32_t matrix[9], scale[2], unused;  // registers from bp::kIndirectMatrix, kIndirectScale
};

// What is the same in a draw call.
struct View {
    uint32_t viewport[6];    // floats: scale x, y, z, offset x, y, z
    uint32_t projection[7];  // six floats, then 1 for orthographic
    uint32_t scissor[3];     // registers: top left, bottom right, offset
};

// ---- for the program

enum class Topology : uint8_t {
    Triangles,
    Lines,   // two indices each; the vertex shader makes a quad of it
    Points,  // one index each; the same
};

// Everything a shader and a pipeline are made for. Settings that have no effect are made the same (0 for most), so that
// there are few different ones.
struct Pipeline {
    VertexLayout layout;
    uint16_t blend;           // bits 0..15 of bp::kBlendMode
    Topology topology;
    uint8_t stages;           // 1..16
    uint8_t coords;           // texture coordinates made by the vertex stage
    uint8_t colors;           // 0..2
    uint8_t indirect_stages;  // 0..4
    uint8_t cull;             // register: 0 none, 1 back, 2 front, 3 all
    uint8_t depth;            // bits of bp::kDepthMode, 0 without a test
    uint8_t pixel_format;     // bits 0..2 format, 6 depth test before the texture
    uint8_t alpha_test;       // comparisons and logic, bits 16..23 of the register
    uint8_t depth_texture;    // bits 0..3 of the register
    uint8_t fog;              // bit 0 projection, 1..3 type, 7 range
    uint8_t vertex_flags;
    static constexpr uint8_t kSecondMatrices = 1;  // and they change something
    uint8_t flags;
    static constexpr uint8_t kFlatDepth = 1, kDestinationAlpha = 2;
    uint8_t swap[8];          // two bit pairs each: the swap tables
    uint8_t unused[3];
    uint32_t indirect_order;  // register, only the stages in use
    uint32_t color_in[16], alpha_in[16], indirect[16];
    uint16_t order[16];       // ten bits for each stage: texture, coordinate, enable, colour
    uint16_t constants[16];   // selected constants, five bits each for colour and alpha
    uint32_t coord_source[8];
    uint32_t normalize;       // a bit for each coordinate: normalised before its second matrix
    uint32_t color_control[2], alpha_control[2];
};

struct TextureUse {
    uint32_t texture;       // number, see TextureCache::find
    uint32_t mode0, mode1;  // filter, wrap; levels
    uint32_t image;         // size and format
    uint32_t address;       // in the game's memory
    bool operator==(const TextureUse&) const = default;
};
struct TextureSet {
    std::array<TextureUse, 8> slot;  // those that are not used are 0
    uint32_t used;                   // bits
    bool operator==(const TextureSet&) const = default;
};

struct DrawCall {
    uint32_t first_index, index_count;
    uint32_t first_object, object_count;
    uint32_t pipeline;  // in FrameBuilder::pipelines
    uint32_t textures;  // in Frame::textures
    uint32_t view;      // in Frame::views
    uint32_t state;     // in Frame::states
    bool vertices_in_frame;  // they are in Frame::vertices, for all of its objects; else in the cached ones (VertexCache::words)
};

// To find an object again in the next frame.
struct ObjectIdentity {
    uint32_t list;      // address of its display list, 0 if it is not in one
    uint32_t place;     // of the draw command in the list; without a list: number of the draw in the frame
    uint32_t use;       // how often the frame has drawn it before
    uint16_t vertices;  // that it has
    Primitive primitive;
};

// So many indices an object of `n` vertices has in Frame::indices.
uint32_t index_count(Primitive p, uint32_t n);

// A copy of the picture to a texture or to the display, registers as they are.
struct Copy {
    uint32_t draws;  // draw calls before it
    uint32_t source, size, address, stride, scale, filter[2], samples[4];
    uint32_t clear_alpha_red, clear_green_blue, clear_depth;
    uint32_t pixel_format;
    uint32_t blend_mode, depth_mode;  // which parts are cleared: those that draws may change
    uint32_t control;
    uint32_t texture;  // the number of the texture that it makes, Copies::kNone: none
    bool scene = false;  // no copy: the scene is drawn here (kSceneDrawn)
    bool to_display() const { return control >> 14 & 1; }
};

// What a draw that is beside the picture would need: its shaders are made before it comes into it.
struct Beside {
    uint32_t pipeline, textures;
    bool operator==(const Beside&) const = default;
};

// The game's frame, up to the copy to the display. If it needs the bytes of a copy before that, the frame comes in
// parts: all but the last end without a copy to the display, and the picture memory goes on into the next one.
struct Frame {
    std::vector<uint32_t> indices;
    std::vector<uint32_t> vertices;  // of draws that are not in a display list
    std::vector<Words> new_vertices;  // what changed in the cached vertices
    std::vector<NewTexture> new_textures;
    std::vector<uint32_t> texels;           // of these; red in the lowest byte, alpha in the highest
    std::vector<uint32_t> old_textures;     // numbers that no later frame uses for what they are now
    std::vector<Object> objects;
    std::vector<ObjectIdentity> identities;  // one for each object
    std::vector<Row> rows;
    std::vector<State> states;
    std::vector<Fog> fogs;
    std::vector<Lights> lights;
    std::vector<Indirect> indirects;
    std::vector<View> views;
    std::vector<TextureSet> textures;
    std::vector<DrawCall> draws;
    std::vector<Beside> beside;
    std::vector<Copy> copies;
    uint64_t triangles = 0;

    bool complete() const { return !copies.empty() && copies.back().to_display(); }
    void clear();  // keeps the memory
};

// The vertices of one draw call for a shader with vertex attributes: each has its object (counted from the first
// one of the call) in a word before the decoded vertex. `cached` is VertexCache::words. Both are added to the end;
// the indices count from the first vertex added.
void copy_vertices(const Frame& frame, const DrawCall& draw, VertexLayout layout, const std::vector<uint32_t>& cached,
                   std::vector<uint32_t>& vertices, std::vector<uint32_t>& indices);

}  // namespace gx
