#version 450
// The objects of the scene at a moment between two pictures: gx::Moves has their matrices of both.
struct Place {
    vec4 clip[4];   // rows
    vec4 coord[2];
};
struct Thing {
    Place now, before;
    uvec4 more;  // first word of the vertices now and before, number
};
layout(std430, set = 0, binding = 0) readonly buffer Things { Thing things[]; };
layout(std430, set = 0, binding = 1) readonly buffer Vertices { float words[]; };
layout(push_constant) uniform Draw {
    vec2 size;      // of the picture, in its pixels
    float time;     // 0: the picture before, 1: this one
    float cell;     // pixels of the picture for one here
    uint first_thing, stride, position, coord;
    float least;    // alpha that hides what is behind
    uint channel, wraps, from_position, slides;
} draw;
layout(location = 0) out vec3 now;
layout(location = 1) out vec3 before;
layout(location = 2) out vec4 coords;  // now, before
layout(location = 3) flat out uint number;

vec4 on(vec4 rows[4], vec4 p) { return vec4(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p), dot(rows[3], p)); }
vec4 at(uint first) { return vec4(words[first], words[first + 1u], words[first + 2u], 1.0); }
vec2 coord(vec4 rows[2], uint vertex, vec4 position) {
    vec4 p = draw.from_position != 0u ? position : vec4(words[vertex + draw.coord], words[vertex + draw.coord + 1u], 0.0, 1.0);
    return vec2(dot(rows[0], p), dot(rows[1], p));
}
void main() {
    uint index = uint(gl_VertexIndex), thing = draw.first_thing + (index >> 16), step = (index & 0xFFFFu) * draw.stride;
    uvec4 more = things[thing].more;
    vec4 p = at(more.x + step + draw.position), q = at(more.y + step + draw.position);
    vec4 a = on(things[thing].now.clip, p), b = on(things[thing].before.clip, q);
    gl_Position = mix(b, a, draw.time);
    now = a.xyw, before = b.xyw;
    coords = vec4(coord(things[thing].now.coord, more.x + step, p), coord(things[thing].before.coord, more.y + step, q));
    number = more.z;
}
