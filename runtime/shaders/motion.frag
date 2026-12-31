#version 450
// How far what is seen here goes from the picture before to this one, which object it is, and in which of the two it can be seen.
layout(constant_id = 0) const int kSlot = -1;  // of the texture that cuts the shape out
layout(set = 1, binding = 0) uniform sampler2D textures[8];
layout(set = 2, binding = 0) uniform isampler2D objects;         // this picture's, not there yet at time 1
layout(set = 2, binding = 1) uniform isampler2D objects_before;
layout(push_constant) uniform Draw {
    vec2 size;
    float time, cell;
    uint first_thing, stride, position, coord;
    float least;
    uint channel, wraps, from_position, slides;
} draw;
layout(location = 0) in vec3 now;
layout(location = 1) in vec3 before;
layout(location = 2) in vec4 coords;
layout(location = 3) flat in uint number;
layout(location = 0) out ivec4 motion;  // 1/16 pixels, number, 1: seen in this picture, 2: in the one before

const float kSlide = 0.125, kFarSlide = 32.0;  // a texture that moves further shows another part of itself instead

bool is(isampler2D objects, vec2 p) {
    return all(greaterThanEqual(p, vec2(0.0))) && all(lessThan(p, draw.size)) && texelFetch(objects, ivec2(p / draw.cell), 0).z == int(number);
}
void write(vec2 way) {
    motion = ivec4(clamp(round(way * 16.0), -32767.0, 32767.0), int(number), 0);
    if (draw.time >= 1.0) return;
    vec2 here = gl_FragCoord.xy * draw.cell;
    motion.w = int(is(objects, here + way * (1.0 - draw.time))) | int(is(objects_before, here - way * draw.time)) << 1;
}

void main() {
    vec2 way = (now.xy / now.z - before.xy / before.z) * 0.5 * draw.size;
    if (draw.slides == 0u) {
        if (kSlot >= 0 && texture(textures[kSlot], coords.xy)[draw.channel] < draw.least) discard;
        write(way);
        return;
    }
    // a texture that slides over its object moves the picture, too
    vec2 slid = coords.xy - coords.zw;
    slid -= round(slid) * vec2(draw.wraps & 1u, draw.wraps >> 1 & 1u);
    vec2 across = dFdx(coords.xy), down = dFdy(coords.xy);
    float area = across.x * down.y - across.y * down.x;
    vec2 coord = coords.xy;
    if (slid != vec2(0.0) && all(lessThan(abs(slid), vec2(kSlide))) && area != 0.0) {
        vec2 more = -vec2(down.y * slid.x - down.x * slid.y, across.x * slid.y - across.y * slid.x) / area * draw.cell;
        if (dot(more, more) < kFarSlide * kFarSlide) way += more, coord -= slid * (1.0 - draw.time);
    }
    if (kSlot >= 0) {
        vec4 seen = textureGrad(textures[kSlot], coord, across, down);
        if (seen[draw.channel] < draw.least) discard;
    }
    write(way);
}
