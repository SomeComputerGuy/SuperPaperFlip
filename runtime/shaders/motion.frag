#version 450
// How far what is seen here has come since the picture before.
layout(constant_id = 0) const int kSlot = -1;  // of the texture that cuts the shape out
const int kPlace = kSlot < 0 ? 0 : kSlot;
layout(constant_id = 1) const bool kSlides = false;
layout(set = 1, binding = 0) uniform sampler2D textures[8];
layout(push_constant) uniform Draw {
    vec2 size;
    float cell, least;
    uint first_thing, stride, position, coord;
    uint channel, wraps, from_position, over;
} draw;
layout(location = 0) in vec3 before;
layout(location = 1) in vec4 coords;
layout(location = 0) out ivec2 motion;  // 1/16 pixels

const float kSlide = 0.125, kFarSlide = 32.0;  // a texture that moves further shows another part of itself instead

void main() {
    if (kSlot >= 0 && texture(textures[kPlace], coords.xy)[draw.channel] < draw.least) discard;
    vec2 way = gl_FragCoord.xy * draw.cell - (before.xy / before.z * 0.5 + 0.5) * draw.size;
    if (kSlides) {  // a texture that slides over its object moves the picture, too
        vec2 slid = coords.xy - coords.zw;
        slid -= round(slid) * vec2(draw.wraps & 1u, draw.wraps >> 1 & 1u);
        vec2 across = dFdx(coords.xy), down = dFdy(coords.xy);
        float area = across.x * down.y - across.y * down.x;
        if (all(lessThan(abs(slid), vec2(kSlide))) && area != 0.0) {
            vec2 more = -vec2(down.y * slid.x - down.x * slid.y, across.x * slid.y - across.y * slid.x) / area * draw.cell;
            if (dot(more, more) < kFarSlide * kFarSlide) way += more;
        }
    }
    motion = draw.over != 0u ? ivec2(32767) : ivec2(clamp(round(way * 16.0), -32000.0, 32000.0));
}
