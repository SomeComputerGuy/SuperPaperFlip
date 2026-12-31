#version 450
#extension GL_GOOGLE_include_directive : require
// The first step of FSR 1: a part of the picture enlarged.
// size: of the part and of the larger picture; look.xy: where the part begins
layout(push_constant) uniform P { vec4 size; vec4 look; vec4 how; } pc;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 result;
#include "fsr.glsl"
#define FSR_EASU_F 1
// nothing beside the part is seen: a gather between its two outermost texels is the last one
vec2 inside(vec2 p) { vec2 all = vec2(textureSize(tex, 0)); return clamp(p, (pc.look.xy + 1.0) / all, (pc.look.xy + pc.size.xy - 1.0) / all); }
AF4 FsrEasuRF(AF2 p) { return textureGather(tex, inside(p), 0); }
AF4 FsrEasuGF(AF2 p) { return textureGather(tex, inside(p), 1); }
AF4 FsrEasuBF(AF2 p) { return textureGather(tex, inside(p), 2); }
#include "../third_party/fsr1/ffx_fsr1.h"
void main() {
    uvec4 a, b, c, d;
    vec2 all = vec2(textureSize(tex, 0));
    FsrEasuConOffset(a, b, c, d, pc.size.x, pc.size.y, all.x, all.y, pc.size.z, pc.size.w, pc.look.x, pc.look.y);
    FsrEasuF(result.rgb, uvec2(gl_FragCoord.xy), a, b, c, d);
    result.a = 1.0;
}
