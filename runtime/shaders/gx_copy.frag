#version 450
#extension GL_GOOGLE_include_directive : require
// A copy of the picture memory that stays on the graphics chip, at our resolution: to the display, or to a texture
// with the colours that a texture unit reads from it.
#include "gx_copy.glsl"
layout(location = 0) out vec4 color;

vec4 row(ivec2 at) { return pixel(ivec2(min(at.x, copy.last.x), clamp(at.y, copy.first_row, copy.last.y))); }

vec4 source(ivec2 at) {
    vec4 c = row(at);
    vec3 sum = c.rgb * copy.weights.y;
    if (copy.row_step != 0) sum += row(at - ivec2(0, copy.row_step)).rgb * copy.weights.x + row(at + ivec2(0, copy.row_step)).rgb * copy.weights.z;
    return vec4(filtered(sum), c.a);
}

// The formats with few bits for a colour keep all of ours, unless the console's 6 bits are asked for.
vec4 as_texture(vec4 c) {
    bool few = option(kSixBits);
    switch (copy.kind) {
    case kDisplay: return vec4(c.rgb, 255.0);
    case kR4: return vec4(widened(c.r, 4));
    case kRA4: return vec4(vec3(widened(c.r, 4)), widened(c.a, 4));
    case kRA8: return c.rrra;
    case kRGB565: return vec4(few ? widened(c.rgb, 5, 6, 5) : c.rgb, 255.0);
    case kRGB5A3:
        if (!few) return c;
        return c.a >= 224.0 ? vec4(widened(c.rgb, 5, 5, 5), 255.0) : vec4(widened(c.rgb, 4, 4, 4), widened(c.a, 3));
    case kRGBA8: return c;
    case kA8: return c.aaaa;
    case kG8: return c.gggg;
    case kB8: return c.bbbb;
    case kRG8: return c.rrrg;
    case kGB8: return c.gggb;
    default: return c.rrrr;
    }
}

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 c;
    if (!option(kHalf)) c = source(copy.origin + at);
    else if (option(kDepth)) c = source(copy.origin + at * 2 + 1);  // the mean of the bytes of two depths is none
    else {
        at = copy.origin + at * 2;
        c = floor((source(at) + source(at + ivec2(1, 0)) + source(at + ivec2(0, 1)) + source(at + ivec2(1, 1))) / 4.0);
    }
    color = as_texture(colored(c)) / 255.0;
}
