#version 450
#extension GL_GOOGLE_include_directive : require
// The pixels of the graphics chip: textures, indirect textures, the 16 stages of TEV, alpha test, depth textures and
// fog. Colours are whole numbers from 0 to 255 in floats: every sum in TEV stays below 2^24, so a 32-bit float holds
// it exactly, and a shift to the right is a division with floor().
//
// EARLY: the depth test comes before the texture, also where the alpha test then drops the pixel.
// WRITES_DEPTH: for depth textures and frozen depth.
#include "gx_state.glsl"
#ifdef EARLY
layout(early_fragment_tests) in;
#endif
layout(set = 1, binding = 0) uniform sampler2D textures[8];

layout(location = 0) flat in uint state;
layout(location = 1) in vec4 colors[2];
layout(location = 3) in vec3 coords[8];
layout(location = 0, index = 0) out vec4 color_out;
layout(location = 0, index = 1) out vec4 blend_out;  // the alpha that blending uses

// ---- textures
vec4 read_texture(uint n, vec2 at, float level) {
    switch (n) {
    case 0u: return textureLod(textures[0], at, level);
    case 1u: return textureLod(textures[1], at, level);
    case 2u: return textureLod(textures[2], at, level);
    case 3u: return textureLod(textures[3], at, level);
    case 4u: return textureLod(textures[4], at, level);
    case 5u: return textureLod(textures[5], at, level);
    case 6u: return textureLod(textures[6], at, level);
    default: return textureLod(textures[7], at, level);
    }
}

// `at` in 1/128 texels; `change`: how far the coordinate moves to the next pixel, to the right and down
vec4 texel(uint n, ivec2 at, vec4 change) {
    uvec4 use = draw.texture_use[n];
    // the chip's logarithm: exponent and the first four bits after it
    float most = (use.x >> 8 & 1u) != 0u ? max(change.x + change.z, change.y + change.w) : max(max(change.x, change.z), max(change.y, change.w));
    int lod = (floatBitsToInt(most) >> 19) - 2032 + (signed_bits(use.x, 9, 8) >> 1);
    bool smaller = lod > 0;
    int low = int(bits(use.y, 0, 8)), high = int(bits(use.y, 8, 8));
    lod = lod > high ? high : max(lod, low);
    uint between = bits(use.x, 5, 2);  // levels: 0 none, 1 nearest, 2 both
    float level = 0.0;
    if (between != 0u && lod > 0) level = between == 1u ? float(lod + 8 >> 4) : float(lod) / 16.0;
    // the sampler chooses its filter by the level too
    if (smaller) level = max(level, 1.0 / 512.0);
    bool linear = (use.x >> (smaller ? 7 : 4) & 1u) != 0u;
    vec2 size = vec2(bits(use.z, 0, 10), bits(use.z, 10, 10)) + 1.0;
    // nearest: not on the border of two texels
    vec2 p = (vec2(at) + (linear ? 0.0 : 0.5)) / (size * 128.0);
    return floor(read_texture(n, p, level) * 255.0 + 0.5);
}

// ---- TEV
vec4 pair_of_registers(int first) {  // red and alpha, blue and green
    uint ra = state_word(state, first), bg = state_word(state, first + 1);
    return vec4(signed_bits(ra, 0, 11), signed_bits(bg, 12, 11), signed_bits(bg, 0, 11), signed_bits(ra, 12, 11));
}

vec4 swapped(vec4 c, uint table) {
    uint rg = swap_pair(int(table) * 2), ba = swap_pair(int(table) * 2 + 1);
    return vec4(c[rg & 3u], c[rg >> 2 & 3u], c[ba & 3u], c[ba >> 2 & 3u]);
}

const float kEighths[8] = float[](255.0, 223.0, 191.0, 159.0, 128.0, 96.0, 64.0, 32.0);
vec4 constant_register(uint n) { return pair_of_registers(kTevConstants + int(n) * 2); }
vec3 constant_color(uint choice) {
    if (choice < 8u) return vec3(kEighths[choice]);
    if (choice < 12u) return vec3(0.0);
    vec4 c = constant_register(choice & 3u);
    return choice < 16u ? c.rgb : vec3(c[(choice >> 2) - 4u]);
}
float constant_alpha(uint choice) {
    if (choice < 8u) return kEighths[choice];
    if (choice < 16u) return 0.0;
    return constant_register(choice & 3u)[(choice >> 2) - 4u];
}

vec4 reg[4];
vec4 tex, raster, konst;

vec3 color_input(uint n) {
    if (n < 8u) return (n & 1u) == 0u ? reg[n >> 1].rgb : reg[n >> 1].aaa;
    switch (n) {
    case 8u: return tex.rgb;
    case 9u: return tex.aaa;
    case 10u: return raster.rgb;
    case 11u: return raster.aaa;
    case 12u: return vec3(255.0);
    case 13u: return vec3(128.0);
    case 14u: return konst.rgb;
    default: return vec3(0.0);
    }
}
float alpha_input(uint n) {
    if (n < 4u) return reg[n].a;
    return n == 4u ? tex.a : n == 5u ? raster.a : n == 6u ? konst.a : 0.0;
}

vec4 low_eight_bits(vec4 v) { return v - 256.0 * floor(v / 256.0); }

const float kScale[4] = float[](1.0, 2.0, 4.0, 1.0), kBias[4] = float[](0.0, 128.0, -128.0, 0.0);

// d + mix(a, b, c), with bias, scale and minus; `control` is the register of colour or alpha from bit 16 on
vec4 combine(vec4 a, vec4 b, vec4 c, vec4 d, uint control) {
    float scale = kScale[control >> 4 & 3u];
    bool half_of_it = (control >> 4 & 3u) == 3u, minus = (control & 4u) != 0u;
    c += step(128.0, c);
    vec4 m = floor(((a * 256.0 + (b - a) * c) * scale + (half_of_it ? 0.0 : minus ? 127.0 : 128.0)) / 256.0);
    vec4 r = (d + kBias[control & 3u]) * scale + (minus ? -m : m);
    return half_of_it ? floor(r / 2.0) : r;
}

// d + (a > b or a == b ? c : 0), of one, two or three colours as one number, or of each
vec4 compare(vec4 a, vec4 b, vec4 c, vec4 d, uint control) {
    uint mode = control >> 4 & 3u;
    const vec3 weights = mode == 0u ? vec3(1.0, 0.0, 0.0) : mode == 1u ? vec3(1.0, 256.0, 0.0) : vec3(1.0, 256.0, 65536.0);
    vec4 x = a, y = b;
    if (mode != 3u) {
        x = vec4(dot(a.rgb, weights));
        y = vec4(dot(b.rgb, weights));
    }
    bvec4 yes = (control & 4u) != 0u ? equal(x, y) : greaterThan(x, y);
    return d + mix(vec4(0.0), c, yes);
}

vec4 limited(vec4 v, uint control) { return (control & 8u) != 0u ? clamp(v, 0.0, 255.0) : clamp(v, -1024.0, 1023.0); }

bool passes(int value, int reference, uint how) {
    return (how & 1u) != 0u && value < reference || (how & 2u) != 0u && value == reference || (how & 4u) != 0u && value > reference;
}

int wrapped(int v, uint how) { return how == 0u ? v : how >= 6u ? 0 : v & ((1 << (15 - int(how) + 1)) - 1); }

float fog_amount(int depth) {
    uint fog = state_word(state, kFog), last = fog_word(fog, 9), first = fog_word(fog, 6);
    // eleven bits of a float's fraction, its exponent and sign
    float a = uintBitsToFloat(first << 12 & 0x7FFFFFFFu | (first >> 19 & 1u) << 31), c = uintBitsToFloat(last << 12 & 0x7FFFFFFFu | (last >> 19 & 1u) << 31);
    if ((first >> 11 & 255u) == 255u && (last >> 11 & 255u) == 255u) {  // both without end: only the sign counts
        a = 0.0;
        c = (first >> 19 & 1u) == 0u && (last >> 19 & 1u) == 0u ? -1e30 : 1e30;
    }
    float z;
    if (a == 0.0) z = 0.0;  // never 0 / 0
    else if ((fog_mode() & 1u) == 0u) z = a * 16777215.0 / float(int(fog_word(fog, 7)) - (depth >> int(bits(fog_word(fog, 8), 0, 5))));
    else z = a * float(depth) / 16777215.0;
    if ((fog_mode() & 0x80u) != 0u) {  // farther away at the sides of the picture
        float x = (floor(gl_FragCoord.x * draw.screen.z) - float(int(bits(fog_word(fog, 0), 0, 10)) - 342)) / draw.screen.x;
        float at = clamp(9.0 - abs(x) * 9.0, 0.0, 9.0);
        int i = int(at);
        float k[2];
        for (int n = 0; n < 2; ++n) {
            int j = min(i + n, 9);
            k[n] = float(bits(fog_word(fog, 1 + j / 2), (j & 1) != 0 ? 0 : 12, 12)) / 64.0;
        }
        float side = mix(k[0], k[1], at - float(i));
        z *= sqrt(x * x + side * side) / side;
    }
    float f = clamp(z - c, 0.0, 1.0);
    switch (fog_mode() >> 1 & 7u) {
    case 4u: return 1.0 - exp2(-8.0 * f);
    case 5u: return 1.0 - exp2(-8.0 * f * f);
    case 6u: return exp2(-8.0 * (1.0 - f));
    case 7u: return exp2(-8.0 * (1.0 - f) * (1.0 - f));
    default: return f;
    }
}

void main() {
    ivec2 fixed_coords[8];
    vec4 changes[8];
    for (int i = 0; i < 8; ++i) {
        fixed_coords[i] = ivec2(0);
        changes[i] = vec4(0.0);
        if (i >= int(coord_count())) continue;
        vec2 at = coords[i].z != 0.0 ? coords[i].xy / coords[i].z : coords[i].xy;
        changes[i] = abs(vec4(dFdx(at), dFdy(at)));
        fixed_coords[i] = ivec2(at * 128.0);
    }
    // a coordinate that does not exist is the first one
    #define COORD(n) ((n) < coord_count() ? (n) : 0u)

    vec4 color[2];  // a colour of 255 at all corners can arrive a little below it
    for (int i = 0; i < 2; ++i) color[i] = floor(clamp(colors[i], 0.0, 255.0) + 1.0 / 32.0);

    uint indirect = state_word(state, kIndirect);
    ivec3 offsets[4];  // of the indirect textures: alpha, blue, green
    for (int i = 0; i < 4; ++i) {
        offsets[i] = ivec3(0);
        if (i >= int(indirect_count())) continue;
        uint from = indirect_order() >> 6 * i, c = COORD(bits(from, 3, 3)), scale = indirect_word(indirect, 9 + i / 2) >> i % 2 * 8;
        ivec2 at = fixed_coords[c] >> ivec2(scale & 15u, scale >> 4 & 15u);
        offsets[i] = ivec3(texel(bits(from, 0, 3), at, changes[c]).abg);
    }

    for (int i = 0; i < 4; ++i) reg[i] = pair_of_registers(kTevColors + 2 * i);
    vec4 raw = vec4(0.0);  // the last texture, for a depth texture
    tex = vec4(0.0);
    ivec2 at = ivec2(0);
    uint last_color = 0u, last_alpha = 0u;
    for (int stage = 0; stage < int(stage_count()); ++stage) {
        uint from = order(stage), c = COORD(bits(from, 3, 3)), cc = color_in(stage), ac = alpha_in(stage), move = indirect_stage(stage);
        int bump = 0;
        ivec2 here = fixed_coords[c];
        if (move != 0u) {
            ivec3 o = offsets[bits(move, 0, 2)];
            uint kind = bits(move, 2, 2), which = bits(move, 7, 2);
            bump = which == 0u ? 0 : o[which - 1u];
            bump = kind == 0u ? bump & 0xF8 : bump << (kind == 1u ? 5 : kind == 2u ? 4 : 3) & 255;
            if (kind != 0u) o >>= int(kind) + 2;
            o += ivec3(move >> 4 & 1u, move >> 5 & 1u, move >> 6 & 1u) * (kind == 0u ? -128 : 1);
            ivec2 moved = ivec2(0);
            uint matrix = bits(move, 9, 2), how = bits(move, 11, 2);
            if (matrix != 0u) {
                uvec3 m = uvec3(indirect_word(indirect, int(matrix) * 3 - 3), indirect_word(indirect, int(matrix) * 3 - 2), indirect_word(indirect, int(matrix) * 3 - 1));
                if (how == 0u) {
                    moved = ivec2(signed_bits(m.x, 0, 11), signed_bits(m.x, 11, 11)) * o.x + ivec2(signed_bits(m.y, 0, 11), signed_bits(m.y, 11, 11)) * o.y +
                            ivec2(signed_bits(m.z, 0, 11), signed_bits(m.z, 11, 11)) * o.z >> 3;
                } else {
                    moved = here * (how == 1u ? o.x : o.y) / 256;
                }
                int shift = 17 - int(bits(m.x, 22, 2) | bits(m.y, 22, 2) << 2 | bits(m.z, 22, 1) << 4);
                moved = shift >= 0 ? moved >> shift : moved << -shift;
            }
            ivec2 base = ivec2(wrapped(here.x, bits(move, 13, 3)), wrapped(here.y, bits(move, 16, 3)));
            at = ((move >> 20 & 1u) != 0u ? at : ivec2(0)) + base + moved;
        } else {
            at = here;
        }
        if ((from >> 6 & 1u) != 0u) {
            raw = coord_count() != 0u ? texel(bits(from, 0, 3), at, changes[c]) : vec4(0.0);
            tex = swapped(raw, bits(ac, 2, 2));
        }
        uint channel = bits(from, 7, 3);
        raster = channel < 2u ? swapped(color[channel], bits(ac, 0, 2)) : vec4(channel == 5u ? bump : channel == 6u ? bump | bump >> 5 : 0);
        uint k = constants(stage);
        konst = vec4(constant_color(k & 31u), constant_alpha(k >> 5));

        vec4 a = low_eight_bits(vec4(color_input(bits(cc, 12, 4)), alpha_input(bits(ac, 13, 3))));
        vec4 b = low_eight_bits(vec4(color_input(bits(cc, 8, 4)), alpha_input(bits(ac, 10, 3))));
        vec4 m = low_eight_bits(vec4(color_input(bits(cc, 4, 4)), alpha_input(bits(ac, 7, 3))));
        vec4 d = vec4(color_input(bits(cc, 0, 4)), alpha_input(bits(ac, 4, 3)));
        vec3 rgb = limited(bits(cc, 16, 2) == 3u ? compare(a, b, m, d, cc >> 16) : combine(a, b, m, d, cc >> 16), cc >> 16).rgb;
        float alpha = limited(bits(ac, 16, 2) == 3u ? compare(a, b, m, d, ac >> 16) : combine(a, b, m, d, ac >> 16), ac >> 16).a;
        last_color = bits(cc, 22, 2);
        last_alpha = bits(ac, 22, 2);
        reg[last_color].rgb = rgb;
        reg[last_alpha].a = alpha;
    }
    vec4 result = low_eight_bits(vec4(reg[last_color].rgb, reg[last_alpha].a));

    uint reference = state_word(state, kAlpha), test = alpha_test();
    bool first = passes(int(result.a), int(reference & 255u), test & 7u), second = passes(int(result.a), int(reference >> 8 & 255u), test >> 3 & 7u);
    uint both = test >> 6;
    if (!(both == 0u ? first && second : both == 1u ? first || second : both == 2u ? first != second : first == second)) discard;

    int depth = clamp(16777216 - int(ceil(gl_FragCoord.z * 16777216.0)), 0, 16777215);  // turned round, see gx.vert
#ifdef WRITES_DEPTH
    if (frozen()) depth = int(clamp(dot(vec3(gl_FragCoord.xy, 1.0), draw.frozen_depth.xyz), 0.0, 16777215.0));
    if (depth_texture() >> 2 != 0u) {
        ivec4 t = ivec4(raw);
        uint kind = depth_texture() & 3u;
        int z = int(state_word(state, kDepthBias)) + (kind == 0u ? t.a : kind == 1u ? t.a << 8 | t.r : t.r << 16 | t.g << 8 | t.b);
        if (depth_texture() >> 2 == 1u) z += depth;
        depth = z & 0xFFFFFF;
    }
    gl_FragDepth = float(16777216 - depth) / 16777216.0;
#endif

    if (fog_mode() != 0u) {
        float f = floor(fog_amount(depth) * 256.0);
        uint c = fog_word(state_word(state, kFog), 10);
        result.rgb = floor((result.rgb * (256.0 - f) + vec3(c >> 16 & 255u, c >> 8 & 255u, c & 255u) * f) / 256.0);
    }

    blend_out = vec4(result.a / 255.0);
    if (destination_alpha()) result.a = float(reference >> 16 & 255u);
    if ((draw.call.z & kSixBits) != 0u && (blend_mode() & 1u) == 0u) {
        ivec4 c = ivec4(result);
        if ((blend_mode() & 4u) != 0u) {
            ivec2 p = ivec2(gl_FragCoord.xy) & 1;
            c.rgb += int[](0, 2, 3, 1)[p.y * 2 + p.x] - (c.rgb >> 6);
        }
        c >>= 2;
        result = vec4(c << 2 | c >> 4);
    }
    color_out = result / 255.0;
}
