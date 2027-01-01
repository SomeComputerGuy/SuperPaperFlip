#version 450
#extension GL_GOOGLE_include_directive : require
// The pixels of the graphics chip: textures, indirect textures, the 16 stages of TEV, alpha test, depth textures and
// fog. Colours are whole numbers from 0 to 255 in floats: every sum in TEV stays below 2^24, so a 32-bit float holds
// it exactly, and a shift to the right is a division with floor().
//
// EARLY: the depth test comes before the texture, also where the alpha test then drops the pixel.
// WRITES_DEPTH: for depth textures, frozen depth and a depth that has to be rounded.
// KEEPS_ALL: the alpha test lets everything pass. ONE_ALPHA: what is blended with is what is written.
// MOST (with FAST, without SMALL): of 16 stages only the first 4 or 8, or all; a state is made quickly from a small shader.
// LAYERS (with SMALL): several draws in one, see gx/same_layers.h. Layer n has the texture n and its colour in the place
// of texture_use[n + 1], the last one in texture_steps[7]: all have the filter and size of the first. They have one coordinate, or each its own.
// STUB: only the first texture, to measure what the rest costs.
#include "gx_state.glsl"
#ifdef EARLY
layout(early_fragment_tests) in;
#endif
layout(set = 1, binding = 0) uniform sampler2D textures[8];

layout(location = 0) in vec4 colors[2];
layout(location = 2) in vec3 coords[kCoords];
#ifdef ONE_ALPHA
layout(location = 0) out vec4 color_out;
#else
layout(location = 0, index = 0) out vec4 color_out;
layout(location = 0, index = 1) out vec4 blend_out;  // the alpha that blending uses
#endif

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

#ifdef FAST
// The chip chooses the level. The sampler lets it see only those of a picture of ours that are larger than the game's.
vec4 read_plain_texture(uint n, vec2 at) {
    switch (n) {
    case 0u: return texture(textures[0], at);
    case 1u: return texture(textures[1], at);
    case 2u: return texture(textures[2], at);
    case 3u: return texture(textures[3], at);
    case 4u: return texture(textures[4], at);
    case 5u: return texture(textures[5], at);
    case 6u: return texture(textures[6], at);
    default: return texture(textures[7], at);
    }
}

// `at` in whole steps
vec4 plain_texel(uint n, vec2 at, vec2 size) {
    // nearest: not on the border of two texels
    vec4 v = read_plain_texture(n, (at + (texture_kind(n) == 1u ? 0.0 : 0.5)) * size);
    return is_short_way() ? v : floor(v * 255.0 + 0.5);
}
#endif

// in texels
vec2 coordinate(uint n) {
    vec3 c = coords[0];
    switch (n) {
    case 1u: c = coords[1]; break;
#if !defined SMALL || defined LAYERS
    case 2u: c = coords[2]; break;
    case 3u: c = coords[3]; break;
    case 4u: c = coords[4]; break;
    case 5u: c = coords[5]; break;
    case 6u: c = coords[6]; break;
    case 7u: c = coords[7]; break;
#endif
    }
    return projective(n) && c.z != 0.0 ? c.xy / c.z : c.xy;
}

#ifdef LAYERS
// all have one size
vec2 layer_place(uint n) {
    vec3 steps = draw.texture_steps[0].xyz;
    return (trunc(in_steps(0u) ? coords[n].xy : coordinate(n) * steps.x) + (texture_kind(n) == 1u ? 0.0 : 0.5)) * steps.yz;
}
#endif

// Which of the levels of ours that are larger than the game's; `from` in texels: how far it moves to the next pixel
float larger_level(vec2 from, uint larger) {
    vec4 change = abs(vec4(dFdx(from), dFdy(from)));
    float most = max(max(change.x, change.z), max(change.y, change.w));
    return most > 0.0 ? clamp(log2(most) + float(larger), 0.0, float(larger)) : 0.0;
}

#ifdef LAYERS
// `at` in the steps of the texture, whole numbers
vec4 texel_of_layer(uint n, vec2 at, float level) {
    vec4 v = read_texture(n, (at + (texture_kind(n) == 1u ? 0.0 : 0.5)) * draw.texture_steps[0].yz, level);
    return is_short_way() ? v : floor(v * 255.0 + 0.5);
}
#else
// `at` in 1/128 texels, whole numbers; `from` in texels: how far it moves to the next pixel says how small the texture is
vec4 texel(uint n, vec2 at, vec2 from) {
    uvec4 use = draw.texture_use[n];
    uint kind = texture_kind(n);
    float level = 0.0;
    bool linear = kind == 1u;
    if (kind == 0u) {
        vec4 change = abs(vec4(dFdx(from), dFdy(from)));
        // the chip's logarithm: exponent and the first four bits after it
        float most = (use.x >> 8 & 1u) != 0u ? max(change.x + change.z, change.y + change.w) : max(max(change.x, change.z), max(change.y, change.w));
        int lod = (floatBitsToInt(most) >> 19) - 2032 + (signed_bits(use.x, 9, 8) >> 1);
        bool smaller = lod > 0;
        int low = int(bits(use.y, 0, 8)), high = int(bits(use.y, 8, 8));
        lod = lod > high ? high : max(lod, low);
        uint between = bits(use.x, 5, 2);  // levels: 0 none, 1 nearest, 2 both
        if (between != 0u && lod > 0) level = between == 1u ? float(lod + 8 >> 4) : float(lod) / 16.0;
        // the sampler chooses its filter by the level too
        if (smaller) level = max(level, 1.0 / 512.0);
        linear = (use.x >> (smaller ? 7 : 4) & 1u) != 0u;
    }
    // a picture of ours in place of the game's: that many of its levels are larger; the others are the game's
    uint larger = bits(use.x, 24, 2);
    if (larger != 0u) {
        float of_ours = larger_level(from, larger);
        level = level > 1.0 / 256.0 ? level + float(larger) : of_ours;
    }
    // nearest: not on the border of two texels
    vec2 p = (at + (linear ? 0.0 : 0.5)) * uintBitsToFloat(use.zw);
    vec4 v = read_texture(n, p, level);
    return is_short_way() ? v : floor(v * 255.0 + 0.5);
}
#endif

// ---- TEV
vec4 swapped(vec4 c, uint table) {
    uint four = table == 0u ? WORD(4) >> 8 : table == 1u ? WORD(4) >> 24 | WORD(5) << 8 : table == 2u ? WORD(5) >> 8 : WORD(5) >> 24 | WORD(6) << 8;
    return vec4(c[four & 3u], c[four >> 2 & 3u], c[four >> 8 & 3u], c[four >> 10 & 3u]);
}

float eighths(uint n) { return float((8u - n) * 32u) - (n < 4u ? 1.0 : 0.0); }  // of 255 or 256
// No index may be too large, not even where its value is not used.
vec3 constant_color(uint choice, vec4 constants[4]) {
    if (choice < 8u) return vec3(eighths(choice));
    if (choice < 12u) return vec3(0.0);
    vec4 c = constants[choice & 3u];
    return choice < 16u ? c.rgb : vec3(c[choice >> 2 & 3u]);
}
float constant_alpha(uint choice, vec4 constants[4]) {
    if (choice < 8u) return eighths(choice);
    if (choice < 16u) return 0.0;
    return constants[choice & 3u][choice >> 2 & 3u];
}

vec4 reg0, reg1, reg2, reg3;  // not an array: some chips keep one in slow memory if its index is not known
vec4 get(uint n) { return n == 0u ? reg0 : n == 1u ? reg1 : n == 2u ? reg2 : reg3; }
void put(uint color, vec3 rgb, uint alpha, float a) {
    switch (color) {
    case 0u: reg0.rgb = rgb; break;
    case 1u: reg1.rgb = rgb; break;
    case 2u: reg2.rgb = rgb; break;
    default: reg3.rgb = rgb;
    }
    switch (alpha) {
    case 0u: reg0.a = a; break;
    case 1u: reg1.a = a; break;
    case 2u: reg2.a = a; break;
    default: reg3.a = a;
    }
}
vec4 tex, raster, konst;
#ifdef FAST
// The low eight bits of the registers and of konst, and these as weights in a mix. Those that a draw begins with come ready.
vec4 low0, low1, low2, low3, low_konst, weight0, weight1, weight2, weight3, konst_weight;
vec4 get_low(uint n) { return n == 0u ? low0 : n == 1u ? low1 : n == 2u ? low2 : low3; }
vec4 get_weight(uint n) { return n == 0u ? weight0 : n == 1u ? weight1 : n == 2u ? weight2 : weight3; }
#endif
vec4 raw;         // the last texture, for a depth texture
vec2 last_at;     // the texture coordinate of the stage before
#ifdef FAST
uint short_colors = 0u;  // registers whose colour (bits 0 to 3) or alpha (4 to 7) is certainly from 0 to 255
bool is_short(uint bit) { return (short_colors >> bit & 1u) != 0u; }
#else
bool is_short(uint bit) { return false; }  // to ask would take longer than what it saves
#endif

#ifdef LAYERS
uint layer;
vec4 layer_texel;
#endif

vec4 low_eight_bits(vec4 v) { return v - 256.0 * floor(v / 256.0); }

vec3 color_input(uint n) {
    if (n < 8u) return (n & 1u) == 0u ? get(n >> 1).rgb : get(n >> 1).aaa;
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
    if (n < 4u) return get(n).a;
    return n == 4u ? tex.a : n == 5u ? raster.a : n == 6u ? konst.a : 0.0;
}
vec4 as_weight(vec4 low) { return (low + step(128.0, low)) / 256.0; }

// a, b and c have only eight bits
#ifdef FAST
vec4 short_input(uint color, uint alpha) {
    vec4 v = vec4(color_input(color), alpha_input(alpha));
    if (color < 8u) v.rgb = (color & 1u) == 0u ? get_low(color >> 1).rgb : get_low(color >> 1).aaa;
    else if (color == 14u) v.rgb = low_konst.rgb;
    if (alpha < 4u) v.a = get_low(alpha).a;
    else if (alpha == 6u) v.a = low_konst.a;
    return v;
}
vec4 weight_input(uint color, uint alpha, vec4 low) {
    vec4 w = as_weight(low);
    if (color < 8u) w.rgb = (color & 1u) == 0u ? get_weight(color >> 1).rgb : get_weight(color >> 1).aaa;
    else if (color == 14u) w.rgb = konst_weight.rgb;
    if (alpha < 4u) w.a = get_weight(alpha).a;
    else if (alpha == 6u) w.a = konst_weight.a;
    return w;
}
#else
vec4 short_input(uint color, uint alpha) { return low_eight_bits(vec4(color_input(color), alpha_input(alpha))); }
vec4 weight_input(uint color, uint alpha, vec4 low) { return as_weight(low); }
#endif

// d + mix(a, b, c), with bias, scale and minus; `control` is the register of colour or alpha from bit 16 on.
// `only`: the mix is a (1) or b (2) whatever the numbers are; c: as weights
vec4 combine(vec4 a, vec4 b, vec4 c, vec4 d, uint control, uint only) {
    uint how = control >> 4 & 3u, add = control & 3u;
    float scale = how == 1u ? 2.0 : how == 2u ? 4.0 : 1.0;
    bool half_of_it = how == 3u, minus = (control & 4u) != 0u;
    vec4 m;
    if (only == 1u) m = a * scale;
    else if (only == 2u) m = b * scale;
    else {
        m = a * scale + floor((b - a) * c * scale + (half_of_it ? 0.0 : minus ? 127.0 / 256.0 : 0.5));
    }
    vec4 r = (d + (add == 1u ? 128.0 : add == 2u ? -128.0 : 0.0)) * scale + (minus ? -m : m);
    return half_of_it ? floor(r / 2.0) : r;
}

// d + (a > b or a == b ? c : 0), of one, two or three colours as one number, or of each
vec4 compare(vec4 a, vec4 b, vec4 c, vec4 d, uint control) {
    uint mode = control >> 4 & 3u;
    vec3 weights = mode == 0u ? vec3(1.0, 0.0, 0.0) : mode == 1u ? vec3(1.0, 256.0, 0.0) : vec3(1.0, 256.0, 65536.0);
    vec4 x = a, y = b;
    if (mode != 3u) {
        x = vec4(dot(a.rgb, weights));
        y = vec4(dot(b.rgb, weights));
    }
    bvec4 yes = (control & 4u) != 0u ? equal(x, y) : greaterThan(x, y);
    return d + mix(vec4(0.0), c, yes);
}

// `within`: d is from 0 to 255 (1), and one of d and the mix is 0 (2), not known (0)
vec4 calculate(vec4 a, vec4 b, vec4 c, vec4 w, vec4 d, uint control, uint only, uint within) {
    vec4 v = (control & 3u) == 3u ? compare(a, b, c, d, control) : combine(a, b, w, d, control, only);
    // without bias and minus: what cannot be too small or too large need not be compared
    bool plain = (control & 7u) == 0u && within != 0u, once = (control >> 4 & 3u) == 0u;
    if ((control & 8u) == 0u) return plain && once ? v : clamp(v, -1024.0, 1023.0);
    return !plain ? clamp(v, 0.0, 255.0) : once && within == 2u ? v : min(v, 255.0);
}

// ---- indirect textures
#ifndef SMALL
ivec3 offsets0 = ivec3(0), offsets1 = ivec3(0), offsets2 = ivec3(0), offsets3 = ivec3(0);  // alpha, blue, green
ivec3 indirect_offset(int i) {
    uint from = indirect_order() >> 6 * i, c = bits(from, 3, 3), scale = indirect_word(9 + i / 2) >> i % 2 * 8;
    vec2 at = coordinate(c < coord_count() ? c : 0u);
    uint n = bits(from, 0, 3);
    vec2 here = vec2(ivec2(at * 128.0) >> ivec2(scale & 15u, scale >> 4 & 15u));
#ifdef FAST
    if (texture_kind(n) != 0u) return ivec3(plain_texel(n, here, uintBitsToFloat(draw.texture_use[n].zw)).abg);
#endif
    return ivec3(texel(n, here, at).abg);
}

int wrapped(int v, uint how) { return how == 0u ? v : how >= 6u ? 0 : v & ((1 << (15 - int(how) + 1)) - 1); }

// where the stage reads its texture; `bump`: a colour channel
vec2 moved_place(uint move, ivec2 here, out int bump) {
    uint which = bits(move, 0, 2);
    ivec3 o = which == 0u ? offsets0 : which == 1u ? offsets1 : which == 2u ? offsets2 : offsets3;
    uint kind = bits(move, 2, 2), part = bits(move, 7, 2);
    bump = part == 0u ? 0 : part == 1u ? o.x : part == 2u ? o.y : o.z;
    bump = kind == 0u ? bump & 0xF8 : bump << (kind == 1u ? 5 : kind == 2u ? 4 : 3) & 255;
    if (kind != 0u) o >>= int(kind) + 2;
    o += ivec3(move >> 4 & 1u, move >> 5 & 1u, move >> 6 & 1u) * (kind == 0u ? -128 : 1);
    ivec2 moved = ivec2(0);
    uint matrix = bits(move, 9, 2), how = bits(move, 11, 2);
    if (matrix != 0u) {
        int m = int(matrix) * 3 - 3;
        uint x = indirect_word(m), y = indirect_word(m + 1), z = indirect_word(m + 2);
        if (how == 0u) {
            moved = ivec2(signed_bits(x, 0, 11), signed_bits(x, 11, 11)) * o.x + ivec2(signed_bits(y, 0, 11), signed_bits(y, 11, 11)) * o.y +
                    ivec2(signed_bits(z, 0, 11), signed_bits(z, 11, 11)) * o.z >> 3;
        } else {
            moved = here * (how == 1u ? o.x : o.y) / 256;
        }
        int shift = 17 - int(bits(x, 22, 2) | bits(y, 22, 2) << 2 | bits(z, 22, 1) << 4);
        moved = shift >= 0 ? moved >> shift : moved << -shift;
    }
    ivec2 base = ivec2(wrapped(here.x, bits(move, 13, 3)), wrapped(here.y, bits(move, 16, 3)));
    return vec2(((move >> 20 & 1u) != 0u ? ivec2(last_at) : ivec2(0)) + base + moved);
}
#endif

#ifdef FAST
// The short way (is_short_way()): `low` and `weight` are those that a draw begins with, or what a stage has written.
vec3 short_color(uint n, bool as_mix) {
    if (n < 8u) return as_mix ? ((n & 1u) == 0u ? get_weight(n >> 1).rgb : get_weight(n >> 1).aaa) : (n & 1u) == 0u ? get_low(n >> 1).rgb : get_low(n >> 1).aaa;
    return n == 13u ? vec3(as_mix ? 129.0 / 256.0 : 128.0 / 255.0) : n == 12u ? vec3(1.0) : n == 14u ? (as_mix ? konst_weight.rgb : low_konst.rgb) : color_input(n);
}
float short_alpha(uint n, bool as_mix) {
    if (n < 4u) return as_mix ? get_weight(n).a : get_low(n).a;
    return n == 6u ? (as_mix ? konst_weight.a : low_konst.a) : alpha_input(n);
}
// as calculate()
vec4 short_combine(vec4 a, vec4 b, vec4 w, vec4 d, uint control, uint only, uint within) {
    uint how = control >> 4 & 3u, add = control & 3u;
    float scale = how == 1u ? 2.0 : how == 2u ? 4.0 : how == 3u ? 0.5 : 1.0;
    vec4 m = only == 1u ? a : only == 2u ? b : only == 3u ? b * w : a + (b - a) * w;
    vec4 v = (control & 4u) != 0u ? d - m : d + m;
    if (add != 0u) v += add == 1u ? 128.0 / 255.0 : -128.0 / 255.0;
    if (scale != 1.0) v *= scale;
    bool plain = (control & 7u) == 0u && within != 0u, once = how == 0u || how == 3u;
    if ((control & 8u) == 0u) return plain && once ? v : clamp(v, -1024.0 / 255.0, 1023.0 / 255.0);
    return !plain ? clamp(v, 0.0, 1.0) : once && within == 2u ? v : min(v, 1.0);
}
#endif

// `from`: texture, coordinate, colour; `cc` and `ac`: the inputs; `move`: indirect textures; `k`: constants
void stage(uint from, uint cc, uint ac, uint move, uint k) {
    int bump = 0;
    bool reads = (from >> 6 & 1u) != 0u;
#ifdef SMALL
    if (reads) {
#else
    if (reads || move != 0u) {
#endif
        // a coordinate that does not exist is the first one
        uint n = bits(from, 3, 3);
        if (n >= coord_count()) n = 0u;
        vec2 at = coordinate(n), here = trunc(at * 128.0);
#ifndef SMALL
        if (move != 0u) here = moved_place(move, ivec2(here), bump);
        last_at = here;
#endif
        if (reads) {
#ifdef LAYERS
            raw = layer_texel;
#else
            uint t = bits(from, 0, 3);
            if (coord_count() == 0u) raw = vec4(0.0);
#ifdef FAST
            else if (texture_kind(t) != 0u && move == 0u) raw = plain_texel(t, trunc(in_steps(n) ? at : at * draw.texture_steps[t].x), draw.texture_steps[t].yz);
#endif
            else raw = texel(t, here, at);
#endif
            tex = swapped(raw, bits(ac, 2, 2));
        }
#ifndef SMALL
    } else {
        last_at = trunc(coordinate(bits(from, 3, 3) < coord_count() ? bits(from, 3, 3) : 0u) * 128.0);
#endif
    }
    uint channel = bits(from, 7, 3);
    if (channel < 2u) {  // from 0 to 255 at the corners, but it can arrive a little beside that
#ifdef LAYERS
        vec4 c = layer < 7u ? uintBitsToFloat(draw.texture_use[layer + 1u]) : draw.texture_steps[7];
        raster = swapped(is_short_way() ? c : floor(c * 255.0 + 0.5), bits(ac, 0, 2));
#else
        vec4 c = channel == 0u ? colors[0] : colors[1];
        raster = swapped(is_short_way() ? c : floor(c + 1.0 / 32.0), bits(ac, 0, 2));
#endif
    } else {
        raster = vec4(channel == 5u ? bump : channel == 6u ? bump | bump >> 5 : 0);
    }
    konst = vec4(constant_color(k & 31u, draw.tev_constants), constant_alpha(bits(k, 5, 5), draw.tev_constants));
#ifdef FAST
    low_konst = vec4(constant_color(k & 31u, draw.low_constants), constant_alpha(bits(k, 5, 5), draw.low_constants));
    if (!is_short_way()) {
        if ((k & 31u) >= 12u) low_konst.rgb = floor(low_konst.rgb * 255.0 + 0.5);
        if (bits(k, 5, 5) >= 16u) low_konst.a = floor(low_konst.a * 255.0 + 0.5);
    }
    konst_weight = as_weight(low_konst);
    if ((k & 31u) >= 12u) konst_weight.rgb = constant_color(k & 31u, draw.constant_weights);
    if (bits(k, 5, 5) >= 16u) konst_weight.a = constant_alpha(bits(k, 5, 5), draw.constant_weights);
    if (is_short_way()) {
        konst /= 255.0;
        if ((k & 31u) < 12u) low_konst.rgb /= 255.0;
        if (bits(k, 5, 5) < 16u) low_konst.a /= 255.0;
    }
#endif

    uint ca = bits(cc, 12, 4), cb = bits(cc, 8, 4), cm = bits(cc, 4, 4), aa = bits(ac, 13, 3), ab = bits(ac, 10, 3), am = bits(ac, 7, 3);
    vec4 a = short_input(ca, aa), b = short_input(cb, ab), m = short_input(cm, am), w = weight_input(cm, am, m);
    uint cd = bits(cc, 0, 4), ad = bits(ac, 4, 3);
    vec4 d = vec4(color_input(cd), alpha_input(ad));
    uint only_color = 0u, only_alpha = 0u, color_within = 0u, alpha_within = 0u;
#ifdef FAST
    only_color = cm == 15u || ca == cb ? 1u : cm == 12u ? 2u : 0u;
    only_alpha = am == 7u || aa == ab ? 1u : 0u;
    color_within = cd == 15u ? 2u : (cd < 8u ? is_short((cd >> 1) + (cd & 1u) * 4u) : cd != 14u) ? (ca == 15u && only_color == 1u ? 2u : 1u) : 0u;
    alpha_within = ad == 7u ? 2u : (ad < 4u ? is_short(ad + 4u) : ad != 6u) ? (aa == 7u && only_alpha == 1u ? 2u : 1u) : 0u;
#endif
    vec3 rgb = calculate(a, b, m, w, d, cc >> 16, only_color, color_within).rgb;
    float alpha = calculate(a, b, m, w, d, ac >> 16, only_alpha, alpha_within).a;
#ifdef FAST
    if (is_short_way()) {
        a = vec4(short_color(ca, false), short_alpha(aa, false)), b = vec4(short_color(cb, false), short_alpha(ab, false));
        w = vec4(short_color(cm, true), short_alpha(am, true)), d = vec4(color_input(cd), alpha_input(ad));
        if (cd == 12u) d.rgb = vec3(1.0);
        if (cd == 13u) d.rgb = vec3(128.0 / 255.0);
        if (only_color == 0u && ca == 15u) only_color = 3u;
        if (only_alpha == 0u && aa == 7u) only_alpha = 3u;
        rgb = short_combine(a, b, w, d, cc >> 16, only_color, color_within).rgb;
        alpha = short_combine(a, b, w, d, ac >> 16, only_alpha, alpha_within).a;
    }
#endif
    uint to_color = bits(cc, 22, 2), to_alpha = bits(ac, 22, 2);
    put(to_color, rgb, to_alpha, alpha);
#ifdef FAST
    vec4 low = vec4(rgb, alpha), all = low_eight_bits(low);
    if (bits(cc, 19, 1) == 0u) low.rgb = all.rgb;
    if (bits(ac, 19, 1) == 0u) low.a = all.a;
    vec4 weight = is_short_way() ? low : as_weight(low);
    switch (to_color) {
    case 0u: low0.rgb = low.rgb, weight0.rgb = weight.rgb; break;
    case 1u: low1.rgb = low.rgb, weight1.rgb = weight.rgb; break;
    case 2u: low2.rgb = low.rgb, weight2.rgb = weight.rgb; break;
    default: low3.rgb = low.rgb, weight3.rgb = weight.rgb;
    }
    switch (to_alpha) {
    case 0u: low0.a = low.a, weight0.a = weight.a; break;
    case 1u: low1.a = low.a, weight1.a = weight.a; break;
    case 2u: low2.a = low.a, weight2.a = weight.a; break;
    default: low3.a = low.a, weight3.a = weight.a;
    }
    short_colors = short_colors & ~(1u << to_color | 16u << to_alpha) | bits(cc, 19, 1) << to_color | bits(ac, 19, 1) << (to_alpha + 4u);
#endif
}

bool passes(int value, int reference, uint how) {
    switch (how) {
    case 0u: return false;
    case 1u: return value < reference;
    case 2u: return value == reference;
    case 3u: return value <= reference;
    case 4u: return value > reference;
    case 5u: return value != reference;
    case 6u: return value >= reference;
    default: return true;
    }
}
#ifdef FAST
// the same for the short way: with fractions of 1, not rounded
bool passes_short(float value, float reference, uint how) {
    const float half_step = 0.5 / 255.0;
    switch (how) {
    case 0u: return false;
    case 1u: return value < reference - half_step;
    case 2u: return value >= reference - half_step && value < reference + half_step;
    case 3u: return value < reference + half_step;
    case 4u: return value >= reference + half_step;
    case 5u: return value < reference - half_step || value >= reference + half_step;
    case 6u: return value >= reference - half_step;
    default: return true;
    }
}
#endif

float fog_amount(int depth) {
    float a = uintBitsToFloat(fog_word(6)), c = uintBitsToFloat(fog_word(9)), z;
    if (a == 0.0) z = 0.0;  // never 0 / 0
    else if ((fog_mode() & 1u) == 0u) z = a * 16777215.0 / float(int(fog_word(7)) - (depth >> int(bits(fog_word(8), 0, 5))));
    else z = a * float(depth) / 16777215.0;
    if ((fog_mode() & 0x80u) != 0u) {  // farther away at the sides of the picture
        float x = (floor(gl_FragCoord.x * draw.screen.z) - float(int(bits(fog_word(0), 0, 10)) - 342)) / draw.screen.x;
        float at = clamp(9.0 - abs(x) * 9.0, 0.0, 9.0);
        int i = int(at);
        float k[2];
        for (int n = 0; n < 2; ++n) {
            int j = min(i + n, 9);
            k[n] = float(bits(fog_word(1 + j / 2), (j & 1) != 0 ? 0 : 12, 12)) / 64.0;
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

#ifndef STUB
// The colour of the pixel. False if the alpha test drops it.
bool colored(out vec4 result) {
    reg0 = draw.tev_colors[0];
    reg1 = draw.tev_colors[1];
    reg2 = draw.tev_colors[2];
    reg3 = draw.tev_colors[3];
#ifdef FAST
    low0 = draw.low_colors[0], weight0 = draw.color_weights[0];
    low1 = draw.low_colors[1], weight1 = draw.color_weights[1];
    low2 = draw.low_colors[2], weight2 = draw.color_weights[2];
    low3 = draw.low_colors[3], weight3 = draw.color_weights[3];
    if (is_short_way()) {
        reg0 /= 255.0, reg1 /= 255.0, reg2 /= 255.0, reg3 /= 255.0;
    } else {
        low0 = floor(low0 * 255.0 + 0.5), low1 = floor(low1 * 255.0 + 0.5), low2 = floor(low2 * 255.0 + 0.5), low3 = floor(low3 * 255.0 + 0.5);
    }
    short_colors = 0u;
#endif
    tex = raw = vec4(0.0);
    last_at = vec2(0.0);
#ifdef FAST
#ifndef SMALL
    if (indirect_count() > 0u) offsets0 = indirect_offset(0);
    if (indirect_count() > 1u) offsets1 = indirect_offset(1);
    if (indirect_count() > 2u) offsets2 = indirect_offset(2);
    if (indirect_count() > 3u) offsets3 = indirect_offset(3);
#endif
#define TWO_STAGES(n, order, constants, c0, c1, a0, a1, i0, i1) \
    if (stage_count() > n) stage(bits(WORD(order), 0, 16), WORD(c0), WORD(a0), WORD(i0), bits(WORD(constants), 0, 16)); \
    if (stage_count() > n + 1u) stage(bits(WORD(order), 16, 16), WORD(c1), WORD(a1), WORD(i1), bits(WORD(constants), 16, 16));
    TWO_STAGES(0u, 56, 64, 8, 9, 24, 25, 40, 41)
    TWO_STAGES(2u, 57, 65, 10, 11, 26, 27, 42, 43)
#ifndef SMALL
#if MOST > 4
    TWO_STAGES(4u, 58, 66, 12, 13, 28, 29, 44, 45)
    TWO_STAGES(6u, 59, 67, 14, 15, 30, 31, 46, 47)
#endif
#if MOST > 8
    TWO_STAGES(8u, 60, 68, 16, 17, 32, 33, 48, 49)
    TWO_STAGES(10u, 61, 69, 18, 19, 34, 35, 50, 51)
    TWO_STAGES(12u, 62, 70, 20, 21, 36, 37, 52, 53)
    TWO_STAGES(14u, 63, 71, 22, 23, 38, 39, 54, 55)
#endif
#endif
#else
    for (int i = 0; i < int(indirect_count()); ++i) {
        ivec3 o = indirect_offset(i);
        if (i == 0) offsets0 = o;
        else if (i == 1) offsets1 = o;
        else if (i == 2) offsets2 = o;
        else offsets3 = o;
    }
    for (int i = 0; i < int(stage_count()); ++i)
        stage(bits(WORD_AT(56 + i / 2), i % 2 * 16, 16), WORD_AT(8 + i), WORD_AT(24 + i), WORD_AT(40 + i), bits(WORD_AT(64 + i / 2), i % 2 * 16, 16));
#endif
    // what the last stage has written
#ifdef FAST
#define LAST(n, c, a) if (stage_count() == n) last = uvec2(WORD(c), WORD(a));
    uvec2 last = uvec2(0u);
    LAST(1u, 8, 24) LAST(2u, 9, 25) LAST(3u, 10, 26) LAST(4u, 11, 27)
#ifndef SMALL
#if MOST > 4
    LAST(5u, 12, 28) LAST(6u, 13, 29) LAST(7u, 14, 30) LAST(8u, 15, 31)
#endif
#if MOST > 8
    LAST(9u, 16, 32) LAST(10u, 17, 33) LAST(11u, 18, 34) LAST(12u, 19, 35) LAST(13u, 20, 36) LAST(14u, 21, 37) LAST(15u, 22, 38) LAST(16u, 23, 39)
#endif
#endif
#else
    uvec2 last = uvec2(WORD_AT(7 + int(stage_count())), WORD_AT(23 + int(stage_count())));
#endif
    uint color = bits(last.x, 22, 2), alpha = bits(last.y, 22, 2);
#ifdef FAST
    result = vec4(get_low(color).rgb, get_low(alpha).a);
#else
    result = low_eight_bits(vec4(get(color).rgb, get(alpha).a));
#endif

#ifdef KEEPS_ALL
    return true;
#else
    uint reference = state_word(kAlpha);
    uint test = alpha_test(), both = test >> 6;
    bool first = passes(int(result.a), int(reference & 255u), test & 7u), second = passes(int(result.a), int(reference >> 8 & 255u), test >> 3 & 7u);
#ifdef FAST
    if (is_short_way()) {
        first = passes_short(result.a, float(reference & 255u) / 255.0, test & 7u);
        second = passes_short(result.a, float(reference >> 8 & 255u) / 255.0, test >> 3 & 7u);
    }
#endif
    return both == 0u ? first && second : both == 1u ? first || second : both == 2u ? first != second : first == second;
#endif
}
#endif

void main() {
#ifdef STUB
    color_out = texture(textures[0], coords[0].xy * 128.0 * uintBitsToFloat(draw.texture_use[0].zw));
#else
    vec4 result;
#ifdef LAYERS
    // the colour is worked out only for the one that is seen
    bool found = false;
    if (layers_moved()) {
        // Each at its own place: to read them all at once takes a small chip less time than to ask after each one.
        vec4 read[8], seen = vec4(0.0);
        uint which = 0u;
#define READ(n) if (layer_count() > n) read[n] = read_plain_texture(n, layer_place(n));
#define CHOOSE(n) if (layer_count() > n) { layer = n; layer_texel = is_short_way() ? read[n] : floor(read[n] * 255.0 + 0.5); if (colored(result)) found = true, which = n, seen = read[n]; }
        READ(0u) READ(1u) READ(2u) READ(3u) READ(4u) READ(5u) READ(6u) READ(7u)
        CHOOSE(0u) CHOOSE(1u) CHOOSE(2u) CHOOSE(3u) CHOOSE(4u) CHOOSE(5u) CHOOSE(6u) CHOOSE(7u)
        layer = which;
        layer_texel = is_short_way() ? seen : floor(seen * 255.0 + 0.5);
    }
    // Pixels next to each other may stop at different layers, and the chip can only choose a level where they go the same way.
    vec2 at = coordinate(0u), here = trunc(in_steps(0u) ? at : at * draw.texture_steps[0].x);
    uint larger = bits(draw.texture_use[0].x, 24, 2);
    float level = 0.0;
    if (!layers_moved() && larger != 0u) level = larger_level(in_steps(0u) ? at / draw.texture_steps[0].x : at, larger);
#define LAYER(n) if (!layers_moved() && !found && layer_count() > n) { layer = n; layer_texel = texel_of_layer(n, here, level); found = colored(result); }
    LAYER(7u) LAYER(6u) LAYER(5u) LAYER(4u) LAYER(3u) LAYER(2u) LAYER(1u) LAYER(0u)
    if (!found) discard;
    colored(result);
#else
    if (!colored(result)) discard;
#endif

    const float k24 = 1.0 / 16777216.0;
    float steps = draw.frozen_depth.w;
    int depth = clamp(16777215 - int(roundEven(gl_FragCoord.z * steps)), 0, 16777215);
#ifdef WRITES_DEPTH
    if (frozen()) depth = int(clamp(dot(vec3(gl_FragCoord.xy, 1.0), draw.frozen_depth.xyz), 0.0, 16777215.0));
    if (depth_texture() >> 2 != 0u && !depth_first()) {
        ivec4 t = ivec4(raw);
        uint kind = depth_texture() & 3u;
        int z = int(state_word(kDepthBias)) + (kind == 0u ? t.a : kind == 1u ? t.a << 8 | t.r : t.r << 16 | t.g << 8 | t.b);
        if (depth_texture() >> 2 == 1u) z += depth;
        depth = z & 0xFFFFFF;
    }
    precise float written = float(16777215 - depth) * k24;
    if (steps == 16777215.0) written += written * k24;  // n / (2^24 - 1), near enough that each n stays itself; a division may be a few steps off
    gl_FragDepth = written;
#endif

    if (fog_mode() != 0u) {
        float f = floor(fog_amount(depth) * 256.0);
        if (is_short_way()) result.rgb = mix(result.rgb, draw.fog_color.rgb / 255.0, f / 256.0);
        else result.rgb = floor((result.rgb * (256.0 - f) + draw.fog_color.rgb * f) / 256.0);
    }

    if (is_short_way() && !(six_bits() && (blend_mode() & 1u) == 0u)) {
#ifndef ONE_ALPHA
        blend_out = result.aaaa;
        if (destination_alpha()) result.a = float(state_word(kAlpha) >> 16 & 255u) / 255.0;
#endif
        color_out = result;
        return;
    }
    if (is_short_way()) result = floor(result * 255.0 + 0.5);
#ifndef ONE_ALPHA
    blend_out = vec4(result.a / 255.0);
    if (destination_alpha()) result.a = float(state_word(kAlpha) >> 16 & 255u);
#endif
    if (six_bits() && (blend_mode() & 1u) == 0u) {
        ivec4 c = ivec4(result);
        if ((blend_mode() & 4u) != 0u) {
            ivec2 p = ivec2(gl_FragCoord.xy) & 1;
            c.rgb += int[](0, 2, 3, 1)[p.y * 2 + p.x] - (c.rgb >> 6);
        }
        c >>= 2;
        result = vec4(c << 2 | c >> 4);
    }
    color_out = result / 255.0;
#endif
}
