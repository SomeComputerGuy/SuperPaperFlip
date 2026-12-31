#version 450
#extension GL_GOOGLE_include_directive : require
// The scene's colours and sharpness, before the game draws its counters and texts on it
// look: saturation, brightness, contrast, 1 / gamma, each 1 when neutral; how.x: sharpening 0 to 1; how.y: for whom the colours are moved apart, 0 nobody, weak in red 1, green 2, blue 3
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
// What the player cannot see of a colour goes into the parts that they can; greys stay. The matrices are those of Machado, Oliveira and Fernandes (2009) for a missing receptor.
const mat3 kSeen[3] = mat3[](mat3(0.152286, 0.114503, -0.003882, 1.052583, 0.786281, -0.048116, -0.204868, 0.099216, 1.051998),
                             mat3(0.367322, 0.280085, -0.011820, 0.860646, 0.672501, 0.042940, -0.227968, 0.047413, 0.968881),
                             mat3(1.255528, -0.078411, 0.004733, -0.076749, 0.930809, 0.691367, -0.178779, 0.147602, 0.303900));
vec3 apart(vec3 c, int who) {
    c = pow(c, vec3(2.2));
    vec3 lost = c - clamp(kSeen[who - 1] * c, 0.0, 1.0);
    c += who == 3 ? vec3(lost.r + 0.7 * lost.b, lost.g + 0.7 * lost.b, 0.0) : vec3(0.0, lost.g + 0.7 * lost.r, lost.b + 0.7 * lost.r);
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2));
}
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    result = texelFetch(tex, at, 0);
    if (pc.how.x > 0.0) FsrRcasF(result.r, result.g, result.b, uvec2(at), uvec4(floatBitsToUint(pc.how.x), 0, 0, 0));
    if (pc.look != vec4(1.0)) result.rgb = coloured(result.rgb);
    if (pc.how.y > 0.0) result.rgb = apart(result.rgb, int(pc.how.y));
}
