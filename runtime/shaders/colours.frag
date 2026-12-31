#version 450
#extension GL_GOOGLE_include_directive : require
// The scene's colours and sharpness, before the game draws its counters and texts on it
// look: saturation, brightness, contrast, 1 / gamma, each 1 when neutral; how.x: sharpening 0 to 1
layout(push_constant) uniform P { vec4 size; vec4 look; vec4 how; } pc;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 result;
#include "fsr.glsl"
#define FSR_RCAS_F 1
AF4 FsrRcasLoadF(ASU2 p) { return texelFetch(tex, clamp(p, ivec2(0), textureSize(tex, 0) - 1), 0); }
void FsrRcasInputF(inout AF1 r, inout AF1 g, inout AF1 b) {}
#include "../third_party/fsr1/ffx_fsr1.h"
vec3 coloured(vec3 c) {
    c = max(c * pc.look.y, 0.0);
    c = (pow(c, vec3(pc.look.w)) - 0.5) * pc.look.z + 0.5;
    c = max(mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, pc.look.x), 0.0);
    return min(c, 1.0);
}
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    result = texelFetch(tex, at, 0);
    if (pc.how.x > 0.0) FsrRcasF(result.r, result.g, result.b, uvec2(at), uvec4(floatBitsToUint(pc.how.x), 0, 0, 0));
    if (pc.look != vec4(1.0)) result.rgb = coloured(result.rgb);
}
