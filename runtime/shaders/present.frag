#version 450
#extension GL_GOOGLE_include_directive : require
#ifdef BETWEEN
layout(push_constant) uniform PC {
    vec4 rect; vec4 opts; vec2 cut; vec2 turn; vec4 part; vec4 tv;
    vec4 between;  // the size of the pictures of the movement; the picture's width and height for 1/16 pixel
    vec4 moment;   // 0 the picture before, 1 this one; offset of the one before
} pc;
#else
layout(push_constant) uniform PC { vec4 rect; vec4 opts; vec2 cut; vec2 turn; vec4 part; vec4 tv; } pc;
#endif
// part: what is shown of the picture, in texels: offset, size
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
#ifdef BETWEEN
#include "between.glsl"
#endif
// Sharp upscaling (opts.y = strength of the extra sharpening; 0 = bilinear, the classic view):
// Catmull-Rom bicubic in 4 bilinear taps and the 2x2 texels in the middle, sharpened against the
// bilinear picture and kept within those 2x2 source texels, so edges get crisper without halos.
// Only where the picture is enlarged.
vec3 upscale(sampler2D tex, vec2 pos, vec2 first, vec2 last, float sharp) {
    vec2 size = vec2(textureSize(tex, 0));
    vec2 tc = floor(pos - 0.5) + 0.5;
    vec2 f = pos - tc, r = 1.0 - f;
    vec2 w0 = -0.5 * f * r * r;
    vec2 w3 = -0.5 * r * f * f;
    vec2 w12 = 1.0 - w0 - w3;
    vec2 m = f * (0.5 + f * (2.0 - 1.5 * f)) / w12;
    vec2 t0 = max(tc - 1.0, first) / size, t3 = min(tc + 2.0, last) / size, t12 = (tc + m) / size, mid = (tc + 0.5) / size;
    vec4 red = textureGather(tex, mid, 0), green = textureGather(tex, mid, 1), blue = textureGather(tex, mid, 2);
    float all = (1.0 + sharp) / (w12.x + w12.y - w12.x * w12.y);
    vec4 k = vec4(vec2(1.0 - m.x, m.x) * m.y, vec2(m.x, 1.0 - m.x) * (1.0 - m.y)) * (w12.x * w12.y * all) -
             vec4(vec2(r.x, f.x) * f.y, vec2(f.x, r.x) * r.y) * sharp;
    vec3 c = textureLod(tex, vec2(t12.x, t0.y), 0.0).rgb * (w12.x * w0.y * all) + textureLod(tex, vec2(t12.x, t3.y), 0.0).rgb * (w12.x * w3.y * all) +
             textureLod(tex, vec2(t0.x, t12.y), 0.0).rgb * (w0.x * w12.y * all) + textureLod(tex, vec2(t3.x, t12.y), 0.0).rgb * (w3.x * w12.y * all) +
             vec3(dot(red, k), dot(green, k), dot(blue, k));
    vec3 low = vec3(min(min(red.x, red.y), min(red.z, red.w)), min(min(green.x, green.y), min(green.z, green.w)), min(min(blue.x, blue.y), min(blue.z, blue.w)));
    vec3 high = vec3(max(max(red.x, red.y), max(red.z, red.w)), max(max(green.x, green.y), max(green.z, green.w)), max(max(blue.x, blue.y), max(blue.z, blue.w)));
    return clamp(c, low, high);
}
// An old television, tv.x: how strongly, 0 to 1; tv.y: its lines from top to bottom; tv.zw: pixels of the display, or of the part of it that shows the picture.
// The lines are darker between them, the more the darker the picture is, and three pixels of the mask let through one colour each; what that takes is given back.
vec3 television(vec3 c) {
    float line = cos(uv.y * pc.tv.y * 6.2831853), wide = max(floor(pc.tv.w / 720.0 + 0.5), 1.0);
    c *= 1.0 + pc.tv.x * 0.35 * mix(1.0, 0.45, max(c.r, max(c.g, c.b))) * -line;
    float third = mod(floor(uv.x * pc.tv.z / wide), 3.0);
    vec3 mask = third < 0.5 ? vec3(1.0, 0.6, 0.6) : third < 1.5 ? vec3(0.6, 1.0, 0.6) : vec3(0.6, 0.6, 1.0);
    c *= mix(vec3(1.0), mask * 1.36, pc.tv.x * 0.45);
    vec2 side = uv * (1.0 - uv) * 4.0;
    return clamp(c * mix(1.0, pow(side.x * side.y, 0.12), pc.tv.x * 0.8), 0.0, 1.0);
}
vec3 seen(sampler2D tex, vec2 from, vec2 at, bool enlarged) {
    vec2 first = from + 0.5, last = from + pc.part.zw - 0.5;  // the middle of the outermost texels: nothing beside the part is seen
    vec2 pos = clamp(from + at * pc.part.zw, first, last);
    return enlarged && pc.opts.y > 0.0 ? upscale(tex, pos, first, last, pc.opts.y) : textureLod(tex, pos / vec2(textureSize(tex, 0)), 0.0).rgb;
}
void main() {
    vec2 d = max(fwidth(uv) * pc.part.zw, vec2(1e-4));  // source texels per screen pixel
    bool enlarged = max(d.x, d.y) < 0.95;
#ifdef BETWEEN
    vec2 at = uv;
    vec3 c = moved(at) ? seen(tex_before, pc.moment.yz, at, enlarged) : seen(tex, pc.part.xy, at, enlarged);
#else
    vec3 c = seen(tex, pc.part.xy, uv, enlarged);
#endif
    c = clamp(c, 0.0, 1.0);
    if (pc.tv.x > 0.0) c = television(c);
    // opts.x: the scan buffer is sRGB, i.e. the display encodes (the window surface is UNORM)
    if (pc.opts.x > 0.5) c = mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
    color = vec4(c * (1.0 - pc.opts.z), 1.0);
}
