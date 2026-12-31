#version 450
// A picture between the last two: the scene of this one, moved back along the way of each object; where something hides it
// there, the scene of the picture before, moved on. What the game drew over its scene stays where it is.
layout(set = 0, binding = 0) uniform isampler2D motion;       // at this moment
layout(set = 0, binding = 1) uniform isampler2D objects;      // in this picture
layout(set = 0, binding = 2) uniform isampler2D objects_before;
layout(set = 0, binding = 3) uniform sampler2D scene;
layout(set = 0, binding = 4) uniform sampler2D scene_before;
layout(set = 0, binding = 5) uniform sampler2D whole;         // with what is over the scene
layout(push_constant) uniform Between {
    ivec2 origin;  // of the picture in `whole`
    ivec2 size;
    float time;
    int cell;
    int covered;   // something is over the scene
} between;
layout(location = 0) out vec4 color;

bool inside(vec2 p) { return all(greaterThanEqual(p, vec2(0.0))) && all(lessThan(p, vec2(between.size))); }
bool is(isampler2D objects, vec2 p, int number) { return inside(p) && texelFetch(objects, ivec2(p) / between.cell, 0).z == number; }

void main() {
    ivec2 here = ivec2(gl_FragCoord.xy);
    ivec4 m = texelFetch(motion, here / between.cell, 0);
    color = texelFetch(whole, here + between.origin, 0);
    if (m.xy == ivec2(0) && texelFetch(objects, here / between.cell, 0).z == m.z) return;
    if (between.covered != 0 && any(greaterThan(abs(color.rgb - texelFetch(scene, here, 0).rgb), vec3(0.5 / 255.0)))) return;
    vec2 way = vec2(m.xy) / 16.0, now = gl_FragCoord.xy + way * (1.0 - between.time), before = gl_FragCoord.xy - way * between.time;
    bool there = is(objects, now, m.z), was = is(objects_before, before, m.z);
    if (there || !was) color = textureLod(scene, clamp(now, vec2(0.5), vec2(between.size) - 0.5) / vec2(between.size), 0.0);
    if (was) color = mix(textureLod(scene_before, before / vec2(between.size), 0.0), color, there ? between.time : 0.0);
}
