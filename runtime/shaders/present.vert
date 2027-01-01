#version 450
layout(push_constant) uniform PC { vec4 rect; vec4 opts; vec2 turn; vec2 unused; vec4 part; vec4 tv; } pc;
layout(location = 0) out vec2 uv;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);   // triangle strip corners
    uv = p * 0.5;
    vec2 at = (pc.rect.xy + uv * pc.rect.zw) * 2.0 - 1.0;  // rect: 0..1 within the window
    gl_Position = vec4(at.x * pc.turn.x - at.y * pc.turn.y, at.x * pc.turn.y + at.y * pc.turn.x, 0.0, 1.0);
}
