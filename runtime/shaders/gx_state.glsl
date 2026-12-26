// What the shaders of the graphics chip read. The words are those of the structures in runtime/src/gx/frame.h;
// vk/gx_renderer.cpp checks the places that are used here.

// ---- one draw call
layout(std140, set = 0, binding = 0) uniform DrawCall {
    uvec4 pipeline[22];  // gx::Pipeline
    uvec4 texture_use[8];  // filter and wrap, levels, size and format of each texture
    vec4 projection[2];  // six numbers, then 1 for orthographic
    vec4 screen;         // pixels of the game: from clip space to the middle of the viewport, x and y; size of one of
                         // our pixels, x and y
    vec4 fit;            // from the game's clip space to that of our viewport: times x and y, plus w times x and y
    vec4 frozen_depth;   // depth = x * column + y * row + z, in our pixels
    uvec4 tables[2];     // first words in Tables: indices, unused, objects, rows; states, fogs, lights, indirects
    uvec4 call;          // first index, first object, options, unused
} draw;

const uint kSixBits = 1u;  // the 6 bits for each colour that the chip keeps, with its dithering

// The words of the pipeline. A shader made for one pipeline has them as constants instead, and everything that
// depends on them is decided when it is compiled.
#ifndef PIPELINE
#define PIPELINE(n) draw.pipeline[(n) >> 2][(n) & 3]
#endif

uint bits(uint v, int low, int count) { return bitfieldExtract(v, low, count); }
int signed_bits(uint v, int low, int count) { return bitfieldExtract(int(v), low, count); }

uint layout_bits() { return bits(PIPELINE(0), 0, 16); }
uint blend_mode() { return bits(PIPELINE(0), 16, 16); }
uint topology() { return bits(PIPELINE(1), 0, 8); }
uint stage_count() { return bits(PIPELINE(1), 8, 8); }
uint coord_count() { return bits(PIPELINE(1), 16, 8); }
uint color_count() { return bits(PIPELINE(1), 24, 8); }
uint indirect_count() { return bits(PIPELINE(2), 0, 8); }
uint alpha_test() { return bits(PIPELINE(3), 0, 8); }
uint depth_texture() { return bits(PIPELINE(3), 8, 8); }
uint fog_mode() { return bits(PIPELINE(3), 16, 8); }
bool second_matrices() { return (PIPELINE(3) >> 24 & 1u) != 0u; }
bool frozen() { return (PIPELINE(4) & 1u) != 0u; }
bool destination_alpha() { return (PIPELINE(4) & 2u) != 0u; }
uint swap_pair(int i) { return bits(PIPELINE(4 + (i + 1) / 4), (i + 1) % 4 * 8, 8); }
uint indirect_order() { return PIPELINE(7); }
uint color_in(int stage) { return PIPELINE(8 + stage); }
uint alpha_in(int stage) { return PIPELINE(24 + stage); }
uint indirect_stage(int stage) { return PIPELINE(40 + stage); }
uint order(int stage) { return bits(PIPELINE(56 + stage / 2), stage % 2 * 16, 16); }
uint constants(int stage) { return bits(PIPELINE(64 + stage / 2), stage % 2 * 16, 16); }
uint coord_source(int i) { return PIPELINE(72 + i); }
bool normalized(int i) { return (PIPELINE(80) >> i & 1u) != 0u; }
uint color_control(int i) { return PIPELINE(81 + i); }
uint alpha_control(int i) { return PIPELINE(83 + i); }

const uint kLines = 1u, kPoints = 2u;

// ---- the tables of the frame
layout(std430, set = 0, binding = 2) readonly buffer Tables { uint words[]; } tables;

uint state_word(uint state, int n) { return tables.words[draw.tables[1].x + state * 58u + uint(n)]; }
const int kCoordRows = 0, kSecondRows = 8, kAmbient = 16, kMaterial = 18, kTevColors = 20, kTevConstants = 28, kCoordScale = 36,
          kAlpha = 52, kDepthBias = 53, kFog = 54, kLights = 55, kIndirect = 56, kLineAndPointSize = 57;
uint fog_word(uint fog, int n) { return tables.words[draw.tables[1].y + fog * 12u + uint(n)]; }
uint light_word(uint lights, int light, int n) { return tables.words[draw.tables[1].z + lights * 128u + uint(light * 16 + n)]; }
uint indirect_word(uint indirect, int n) { return tables.words[draw.tables[1].w + indirect * 12u + uint(n)]; }
