// What the shaders of the graphics chip read. The words are those of the structures in runtime/src/gx/frame.h;
// vk/gx_renderer.cpp checks the places that are used here.
//
// FAST: the shader is made for one pipeline. Its words are constants, set when the pipeline is built, and everything
// that depends on them is decided then. Without FAST the same code asks for them at every vertex and pixel.
// SMALL (with FAST): at most two texture coordinates and four stages, no indirect textures.

// ---- one draw call
layout(std140, set = 0, binding = 0) uniform DrawCall {
    uvec4 pipeline[22];  // gx::Pipeline
    uvec4 texture_use[8];  // of each texture: filter and wrap (from bit 24 on: levels of ours, larger than the game's), levels, 1 / width and 1 / height in 1/128 texels (floats)
    vec4 projection[2];  // six numbers, then 1 for orthographic
    vec4 screen;         // pixels of the game: from clip space to the middle of the viewport, x and y; size of one of
                         // our pixels, x and y
    vec4 fit;            // from the game's clip space to that of our viewport: times x and y, plus w times x and y
    vec4 frozen_depth;   // depth = x * column + y * row + z, in our pixels; w: steps of our picture of it from 0 to 1
    uvec4 tables;        // first word of the indices, of the lights; first four words of the objects, of the rows
    uvec4 call;          // first index, first object, options, unused
    uvec4 state[15];     // gx::State
    vec4 tev_colors[4], tev_constants[4];  // its registers as numbers
    uvec4 fog[3];        // gx::Fog; the first and the last parameter as floats
    vec4 fog_color;
    uvec4 indirect[3];   // gx::Indirect
    vec4 low_colors[4], low_constants[4];        // the low eight bits of tev_colors and tev_constants, as fractions from 0 to 1
    vec4 color_weights[4], constant_weights[4];  // the same as weights in a mix, 0 to 1 in steps of 1/256
    vec4 texture_steps[8];  // of each texture: steps that a texel has for its coordinate, 1 / width and 1 / height in these
} draw;

// With shifts: not every compiler works out a bitfieldExtract() or bitCount() of constants.
uint bits(uint v, int low, int count) { return v >> low & (1u << count) - 1u; }
int signed_bits(uint v, int low, int count) { return bitfieldExtract(int(v), low, count); }

// The words of the pipeline. WORD(n) with a plain number for n, else WORD_AT(n), which only the general shader has.
#ifdef FAST
#define WORD(n) k##n
#define W(n) layout(constant_id = n) const uint k##n = 0u;
W(0) W(1) W(2) W(3) W(4) W(5) W(6) W(7) W(8) W(9) W(10) W(11) W(12) W(13) W(14) W(15) W(16) W(17) W(18) W(19) W(20) W(21) W(22) W(23)
W(24) W(25) W(26) W(27) W(28) W(29) W(30) W(31) W(32) W(33) W(34) W(35) W(36) W(37) W(38) W(39) W(40) W(41) W(42) W(43) W(44) W(45)
W(46) W(47) W(48) W(49) W(50) W(51) W(52) W(53) W(54) W(55) W(56) W(57) W(58) W(59) W(60) W(61) W(62) W(63) W(64) W(65) W(66) W(67)
W(68) W(69) W(70) W(71) W(72) W(73) W(74) W(75) W(76) W(77) W(78) W(79) W(80) W(81) W(82) W(83) W(84)
W(85)  // gfx::GxPipelines::Key::textures
W(86)  // gfx::GxPipelines::Key::options
uint texture_kind(uint n) { return bits(k85, int(n) * 2, 2); }
bool six_bits() { return (k86 & 1u) != 0u; }
uint layer_count() { return bits(k86, 4, 4); }
bool layers_moved() { return (k86 & 256u) != 0u; }  // each has its own coordinate, with the rows of its number
// The colours are fractions from 0 to 1 and only the last one is rounded: gfx::GxPipelines::short_options() says where that is
// the same picture but for the last bit of a colour.
bool is_short_way() { return (k86 & 512u) != 0u; }
// The corners have this coordinate in the steps of the one texture that is read with it.
bool in_steps(uint n) { return n < 2u && (k86 >> 10 + 4 * int(n) & 8u) != 0u; }
uint stepped_texture(uint n) { return k86 >> 10 + 4 * int(n) & 7u; }
#else
bool is_short_way() { return false; }
#define WORD_AT(n) draw.pipeline[(n) >> 2][(n) & 3]
#define WORD(n) WORD_AT(n)
uint texture_kind(uint n) { return 0u; }
bool six_bits() { return (draw.call.z & 1u) != 0u; }
#endif

#if defined SMALL && !defined LAYERS
const int kCoords = 2;
#else
const int kCoords = 8;
#endif

uint layout_bits() { return bits(WORD(0), 0, 16); }
uint blend_mode() { return bits(WORD(0), 16, 16); }
uint topology() { return bits(WORD(1), 0, 8); }
uint stage_count() { return bits(WORD(1), 8, 8); }
uint coord_count() { return bits(WORD(1), 16, 8); }
uint color_count() { return bits(WORD(1), 24, 8); }
uint indirect_count() { return bits(WORD(2), 0, 8); }
bool depth_first() { return (WORD(2) >> 30 & 1u) != 0u; }  // the depth test comes before the texture
uint alpha_test() { return bits(WORD(3), 0, 8); }
uint depth_texture() { return bits(WORD(3), 8, 8); }
uint fog_mode() { return bits(WORD(3), 16, 8); }
bool second_matrices() { return (WORD(3) >> 24 & 1u) != 0u; }
bool frozen() { return (WORD(4) & 1u) != 0u; }
bool destination_alpha() { return (WORD(4) & 2u) != 0u; }
uint indirect_order() { return WORD(7); }
uint coord_source(uint n) {
#ifdef FAST
    switch (n) {
    case 0u: return WORD(72);
    case 1u: return WORD(73);
#ifndef SMALL
    case 2u: return WORD(74);
    case 3u: return WORD(75);
    case 4u: return WORD(76);
    case 5u: return WORD(77);
    case 6u: return WORD(78);
    case 7u: return WORD(79);
#endif
    default: return 0u;
    }
#else
    return WORD_AT(72 + int(n));
#endif
}
bool normalized(int i) { return (WORD(80) >> i & 1u) != 0u; }
uint color_control(int i) { return i == 0 ? WORD(81) : WORD(82); }
uint alpha_control(int i) { return i == 0 ? WORD(83) : WORD(84); }

// s and t have to be divided by the third number; else that is 1
bool projective(uint n) {
    uint source = coord_source(n), kind = bits(source, 4, 3);
    return kind == 0u ? second_matrices() || (source & 2u) != 0u : kind == 1u;
}

const uint kLines = 1u, kPoints = 2u;

uint state_word(int n) { return draw.state[n >> 2][n & 3]; }
const int kCoordRows = 0, kSecondRows = 8, kAmbient = 16, kMaterial = 18, kCoordScale = 36, kAlpha = 52, kDepthBias = 53, kLineAndPointSize = 57;
uint fog_word(int n) { return draw.fog[n >> 2][n & 3]; }
uint indirect_word(int n) { return draw.indirect[n >> 2][n & 3]; }
