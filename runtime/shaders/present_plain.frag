#version 450
#extension GL_GOOGLE_include_directive : require
// present.frag without its sharpening and its change of colours, which small graphics chips do in a fraction of the time.
#ifdef BETWEEN
layout(push_constant) uniform PC {
    vec4 rect; vec4 opts; vec2 turn; vec2 unused; vec4 part; vec4 tv;
    vec4 between;  // the size of the pictures of the movement; the picture's width and height for 1/16 pixel
    vec4 moment;   // 0 the picture before, 1 this one; offset of the one before
} pc;
#else
layout(push_constant) uniform PC { vec4 rect; vec4 opts; vec2 turn; vec2 unused; vec4 part; vec4 tv; } pc;
#endif
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
#ifdef BETWEEN
#include "between.glsl"
#endif
vec4 seen(sampler2D tex, vec2 from, vec2 at) {
    vec2 pos = clamp(from + at * pc.part.zw, from + 0.5, from + pc.part.zw - 0.5);
    return vec4(textureLod(tex, pos / vec2(textureSize(tex, 0)), 0.0).rgb, 1.0);
}
void main() {
#ifdef BETWEEN
    vec2 at = uv;
    color = moved(at) ? seen(tex_before, pc.moment.yz, at) : seen(tex, pc.part.xy, at);
#else
    color = seen(tex, pc.part.xy, uv);
#endif
}
