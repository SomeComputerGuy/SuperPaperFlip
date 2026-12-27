// Copies of the picture memory: what a copy makes of its pixels. For the copy that stays on the graphics chip
// (gx_copy.frag) and for the bytes that the game sees (gx_copy.comp). Colours are whole numbers from 0 to 255 in floats.
layout(set = 0, binding = 0) uniform sampler2D picture;  // colour or depth
layout(push_constant) uniform Copy {
    ivec2 origin;       // of the copied part
    ivec2 last;         // last pixel of the picture memory that counts
    int first_row;
    int row_step;       // from a row to its neighbours; 0: no filter
    uint kind;          // CopyShape::Kind, or kDisplay
    uint options;
    vec3 weights;       // of the row above, this one, the one below; in 64ths
    float gamma;        // 1 / gamma
    vec2 scale;         // only for the bytes: our pixels for one of the game's
    ivec2 size;         // only for the bytes: of the texture
} copy;

const uint kR4 = 0u, kRA4 = 2u, kRA8 = 3u, kRGB565 = 4u, kRGB5A3 = 5u, kRGBA8 = 6u, kA8 = 7u, kG8 = 9u, kB8 = 10u, kRG8 = 11u, kGB8 = 12u, kDisplay = 13u;  // the others are R8
const uint kHalf = 1u, kDepth = 2u, kAlpha = 4u, kLuminance = 8u, kSixBits = 16u, kDepthTurned = 32u;
bool option(uint o) { return (copy.options & o) != 0u; }

// n bits made into 8, as when a texture is read
float widened(float v, int n) {
    int b = int(v) >> 8 - n;
    return float(n == 3 ? b << 5 | b << 2 | b >> 1 : n == 4 ? b * 17 : n == 5 ? b << 3 | b >> 2 : b << 2 | b >> 4);
}
vec3 widened(vec3 v, int r, int g, int b) { return vec3(widened(v.r, r), widened(v.g, g), widened(v.b, b)); }

vec4 pixel(ivec2 at) {
    vec4 p = texelFetch(picture, at, 0);
    if (option(kDepth)) {  // see DepthPicture in gx_pipelines.h
        // not by adding a half: from 2^23 on a float has none
        int d = option(kDepthTurned) ? 16777215 - int(roundEven(p.r * 16777215.0)) : int(roundEven(p.r * 16777216.0));
        d = clamp(d, 0, 16777215);
        return vec4(d >> 16, d >> 8 & 255, d & 255, 255);
    }
    p = floor(p * 255.0 + 0.5);
    return vec4(p.rgb, option(kAlpha) ? p.a : 255.0);
}

// A sum of rows in 64ths. The chip has nine bits for it, then takes 255 for everything above.
vec3 filtered(vec3 sum) {
    vec3 c = floor(sum / 64.0);
    return min(c - 512.0 * floor(c / 512.0), 255.0);
}

// after the filter, before the format
vec4 colored(vec4 c) {
    if (copy.gamma != 1.0) c.rgb = floor(pow(c.rgb / 255.0, vec3(copy.gamma)) * 255.0 + 0.5);
    if (option(kLuminance)) {
        c.rgb = floor(vec3(dot(c.rgb, vec3(66.0, 129.0, 25.0)) + 4096.0, dot(c.rgb, vec3(-38.0, -74.0, 112.0)) + 32768.0, dot(c.rgb, vec3(112.0, -94.0, -18.0)) + 32768.0) / 256.0 + 0.5);
    }
    return c;
}
