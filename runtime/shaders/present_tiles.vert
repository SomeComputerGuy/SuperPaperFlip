#version 450
// present.vert for a moment between two pictures, in tiles: where everything around a tile moves the same way its corners are moved, and it costs no
// more than a picture of the game; only the others are looked up pixel by pixel (between.glsl).
layout(constant_id = 0) const int kTile = 8;
layout(constant_id = 1) const bool kRough = false;
layout(push_constant) uniform PC {
    vec4 rect; vec4 opts; vec2 turn; vec2 unused; vec4 part; vec4 tv;
    vec4 between;
    vec4 moment;  // w: 1: all tiles are looked up
} pc;
layout(set = 0, binding = 2) uniform isampler2D motion;
layout(set = 0, binding = 4) uniform sampler2D rough;
layout(location = 0) out vec2 uv;
void main() {
    const ivec2 kCorners[6] = {ivec2(0), ivec2(1, 0), ivec2(0, 1), ivec2(0, 1), ivec2(1, 0), ivec2(1)};
    ivec2 tiles = textureSize(rough, 0), tile = ivec2(gl_VertexIndex / 6 % tiles.x, gl_VertexIndex / 6 / tiles.x);
    vec2 one = 1.0 / vec2(tiles), at = vec2(tile) * one;
    // the tile, and what comes from the eight around it
    float around = texelFetch(rough, tile, 0).r + textureLod(rough, at, 0.0).g + textureLod(rough, at + one, 0.0).g + textureLod(rough, at + vec2(one.x, 0.0), 0.0).g + textureLod(rough, at + vec2(0.0, one.y), 0.0).g;
    if ((pc.moment.w > 0.5 || around > 0.01) != kRough) {
        uv = vec2(0.0);
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }
    vec2 cell = min(vec2((tile + kCorners[gl_VertexIndex % 6]) * kTile), pc.between.xy);
    uv = cell / pc.between.xy;
    vec2 p = (pc.rect.xy + uv * pc.rect.zw) * 2.0 - 1.0;
    gl_Position = vec4(p.x * pc.turn.x - p.y * pc.turn.y, p.x * pc.turn.y + p.y * pc.turn.x, 0.0, 1.0);
    if (!kRough) {
        ivec2 way = texelFetch(motion, min(ivec2(cell), textureSize(motion, 0) - 1), 0).xy;
        if (way.x != 32767) uv += vec2(way) * pc.between.zw * (1.0 - pc.moment.x);
    }
}
