#version 450
// present.frag without its sharpening and its change of colours, which small graphics chips do in a fraction of the time.
layout(push_constant) uniform PC { vec4 rect; vec4 opts; vec2 cut; vec2 turn; vec4 part; vec4 tv; } pc;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
void main() {
    vec2 pos = clamp(pc.part.xy + uv * pc.part.zw, pc.part.xy + 0.5, pc.part.xy + pc.part.zw - 0.5);
    color = vec4(textureLod(tex, pos / vec2(textureSize(tex, 0)), 0.0).rgb, 1.0);
}
