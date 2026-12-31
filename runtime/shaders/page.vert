#version 450
// `light`: 1 adds its light to what is there, 0 covers that
layout(push_constant) uniform PC { vec2 size; float light; } pc;
layout(location = 0) in vec2 at;
layout(location = 1) in vec2 from;
layout(location = 2) in vec4 bgra;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 tint;
void main() {
    uv = from;
    tint = vec4(bgra.bgr * bgra.a, bgra.a * (1.0 - pc.light));
    gl_Position = vec4(at / pc.size * 2.0 - 1.0, 0.0, 1.0);
}
