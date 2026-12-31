#version 450
// Paper shadows: what lies in front throws a soft shadow down and to the right on what is behind it, before the counters are drawn.
// look: the distance is look.y / (look.x - depth * look.z), or if how.z the product; look.w: the strength; how.xy: how far the shadow falls, in texels
layout(push_constant) uniform P { vec4 size; vec4 look; vec4 how; } pc;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(set = 0, binding = 1) uniform sampler2D depths;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 result;
float away(vec2 at) {
    float d = texelFetch(depths, clamp(ivec2(at), ivec2(0), textureSize(depths, 0) - 1), 0).r;
    if (d <= 0.0) return 1e6;  // nothing drawn there
    float below = pc.look.x - d * pc.look.z;
    if (pc.how.z != 0.0) return pc.look.y * below;
    return below < -1.0 ? pc.look.y / below : 1e6;
}
void main() {
    result = texelFetch(tex, ivec2(gl_FragCoord.xy), 0);
    float here = away(gl_FragCoord.xy), dark = 0.0;
    if (here > 9e5) return;
    const vec2 kAround[8] = vec2[](vec2(-0.7, -0.3), vec2(-0.2, -0.8), vec2(0.4, -0.7), vec2(0.8, -0.1), vec2(0.6, 0.5), vec2(0.1, 0.9), vec2(-0.5, 0.6), vec2(0.0, 0.0));
    for (int i = 0; i < 8; i++) {
        float gap = here - away(gl_FragCoord.xy - pc.how.xy * (1.0 + 0.45 * kAround[i]));
        dark += smoothstep(6.0, 25.0, gap) * (1.0 - smoothstep(350.0, 900.0, gap));
    }
    result.rgb *= 1.0 - pc.look.w * dark / 8.0;
}
