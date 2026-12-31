#version 450
#extension GL_GOOGLE_include_directive : require
// Transform, light and texture coordinates of the graphics chip. There are no vertex attributes: the index is a
// vertex in the lower 16 bits and an object of the draw call in the upper 16.
#include "gx_state.glsl"
layout(std430, set = 0, binding = 1) readonly buffer Vertices { uint words[]; } vertices;  // the cached ones, or those of the frame

// the tables of the frame, as single words and as fours
layout(std430, set = 0, binding = 2) readonly buffer Tables { uint words[]; } tables;
layout(std430, set = 0, binding = 3) readonly buffer Fours { uvec4 fours[]; } same_tables;

layout(location = 0) out vec4 colors[2];  // 0 to 255 (is_short_way(): to 1)
layout(location = 2) out vec3 coords[kCoords];  // in texels: s, t, and what they are divided by
invariant gl_Position;

const uint kNone = 0xFFFFFFFFu;  // no rows
struct Vertex {
    uint first;     // word
    uint position;  // rows
    uint normal;
    uint matrices[2];
};
uint word(Vertex v, uint n) { return vertices.words[v.first + n]; }
float number(Vertex v, uint n) { return uintBitsToFloat(word(v, n)); }
vec3 three(Vertex v, uint n) { return vec3(number(v, n), number(v, n + 1u), number(v, n + 2u)); }

// words before a part of the vertex
uint place(uint part) {
    uint l = layout_bits() & ((1u << part) - 1u);
    uint pairs = (l >> 6 & 0x55u) + (l >> 7 & 0x55u);
    pairs = (pairs & 0x33u) + (pairs >> 2 & 0x33u);
    return (l & 1u) * 2u + (l >> 1 & 1u) * 3u + (l >> 2 & 1u) * 3u + (l >> 3 & 1u) * 6u + (l >> 4 & 1u) + (l >> 5 & 1u) + 2u * ((pairs & 15u) + (pairs >> 4));
}
bool has(uint part) { return (layout_bits() >> part & 1u) != 0u; }

vec4 row(uint n) { return uintBitsToFloat(same_tables.fours[draw.tables.w + n]); }
uint light_word(int light, int n) { return tables.words[draw.tables.y + uint(light * 16 + n)]; }

Vertex fetch(uint index) {
    Vertex v;
    uvec4 object = same_tables.fours[draw.tables.z + draw.call.y + (index >> 16)];
    v.position = object.y;
    v.normal = object.z;
    uint stride = place(14u);
    v.first = object.x + (index & 0xFFFFu) * stride;
    v.matrices[0] = v.matrices[1] = 0u;
    if (has(0u)) {
        v.matrices[0] = word(v, 0u);
        v.matrices[1] = word(v, 1u);
        v.position += v.matrices[0] & 63u;
        if (v.normal != kNone) v.normal += v.matrices[0] & 31u;
    }
    return v;
}

vec3 view_position(Vertex v) {
    precise vec4 p = vec4(three(v, place(1u)), 1.0);
    precise vec3 r = vec3(dot(row(v.position), p), dot(row(v.position + 1u), p), dot(row(v.position + 2u), p));
    return r;
}
// The chip has depth from -w (near) to 0 (far). It is turned round, w near and 0 far, because floats are finest at 0:
// most of a picture is near the far end, and pictures lie on each other in one plane. The viewport makes of it what our
// picture of the depth has (DepthPicture in gx_pipelines.h).
vec4 clip_position(vec3 p) {
    vec4 a = draw.projection[0], b = draw.projection[1];
    precise vec4 r;
    if (b.z != 0.0) r = vec4(a.x * p.x + a.y, a.z * p.y + a.w, -(b.x * p.z + b.y), 1.0);
    else r = vec4(a.x * p.x + a.y * p.z, a.z * p.y + a.w * p.z, -(b.x * p.z + b.y), -p.z);
    return r;
}

vec3 unit(vec3 v) {
    float l = length(v);
    return l > 0.0 ? v / l : vec3(0.0);
}

// ---- light
vec4 from_register(uint c) { return vec4(c >> 24, c >> 16 & 255u, c >> 8 & 255u, c & 255u); }

vec3 light_three(int light, int n) { return uintBitsToFloat(uvec3(light_word(light, n), light_word(light, n + 1), light_word(light, n + 2))); }
float divide(float n, float d) { return d == 0.0 ? (n > 0.0 ? 1.0 : 0.0) : n / d; }

// how much of a light arrives
float arriving(int light, uint control, vec3 position, vec3 normal) {
    vec3 angle = light_three(light, 4), distance = light_three(light, 7);
    vec3 to = light_three(light, 10) - position, direction = light_three(light, 13);
    uint attenuation = bits(control, 9, 2), diffuse = bits(control, 7, 2);
    float a = 1.0;
    if (attenuation == 1u) {  // highlight
        to = unit(to);
        a = dot(to, normal) >= 0.0 ? max(0.0, dot(direction, normal)) : 0.0;
        vec3 powers = vec3(1.0, a, a * a);
        if (diffuse != 0u) distance = unit(distance);
        a = divide(max(0.0, dot(powers, angle)), dot(powers, distance));
    } else if (attenuation == 3u) {  // spot
        float d2 = dot(to, to), d = sqrt(d2);
        to = d > 0.0 ? to / d : vec3(0.0);
        a = max(0.0, dot(to, direction));
        a = divide(max(0.0, dot(vec3(1.0, a, a * a), angle)), dot(vec3(1.0, d, d2), distance));
    } else {
        to = unit(to);
        if (to == vec3(0.0)) to = normal;
    }
    if (diffuse == 1u) a *= dot(to, normal);
    else if (diffuse == 2u) a *= max(0.0, dot(to, normal));
    return a;
}

vec4 light_sum(uint control, vec4 ambient, vec3 position, vec3 normal) {
    uint used = bits(control, 2, 4) | bits(control, 11, 4) << 4;
    vec4 sum = ambient;
    for (int i = 0; i < 8; ++i) {
        if ((used >> i & 1u) != 0u) sum += from_register(light_word(i, 3)) * arriving(i, control, position, normal);
    }
    sum = clamp(trunc(sum), 0.0, 255.0);
    return sum + step(128.0, sum);  // 0 to 256
}

vec4 color(Vertex v, int i, vec3 position, vec3 normal) {
    // a vertex with only one colour has it in the first channel
    uint part = i == 0 ? (has(4u) ? 4u : 5u) : 5u;
    vec4 own = vec4(255.0);
    if (has(part) && (i == 0 || has(4u))) {
        uint c = word(v, place(part));
        own = vec4(c & 255u, c >> 8 & 255u, c >> 16 & 255u, c >> 24);
    }
    vec4 material = from_register(state_word(kMaterial + i)), ambient = from_register(state_word(kAmbient + i));
    uint c = color_control(i), a = alpha_control(i);
    vec4 r = vec4((c & 1u) != 0u ? own.rgb : material.rgb, (a & 1u) != 0u ? own.a : material.a);
    if ((c & 2u) != 0u) r.rgb = floor(r.rgb * light_sum(c, (c & 64u) != 0u ? own : ambient, position, normal).rgb / 256.0);
    if ((a & 2u) != 0u) r.a = floor(r.a * light_sum(a, (a & 64u) != 0u ? own : ambient, position, normal).a / 256.0);
    return r;
}

// ---- texture coordinates
// `rows`: the first word for the rows of its matrix is that of this coordinate
vec3 regular_coord(Vertex v, int i, int rows) {
    uint source = coord_source(uint(i)), from = bits(source, 7, 5);
    vec4 p = vec4(0.0, 0.0, 1.0, 1.0);
    if (from == 0u) p.xyz = three(v, place(1u));
    else if (from == 1u) p.xyz = has(2u) ? three(v, place(2u)) : vec3(0.0);
    else if (from == 3u) p.xyz = has(3u) ? three(v, place(3u)) : vec3(0.0);
    else if (from == 4u) p.xyz = has(3u) ? three(v, place(3u) + 3u) : vec3(0.0);
    else if (from >= 5u && from <= 12u && has(from + 1u)) {
        uint at = place(from + 1u);
        p.xy = vec2(number(v, at), number(v, at + 1u));
    }
    p = mix(p, vec4(1.0), isnan(p));
    if ((source & 4u) == 0u) p.z = 1.0;
    uint first = state_word(kCoordRows + rows) + (i < 4 ? v.matrices[0] >> (6 + 6 * i) & 63u : v.matrices[1] >> (6 * (i - 4)) & 63u);
    vec3 r = vec3(dot(row(first), p), dot(row(first + 1u), p), 1.0);
    if ((source & 2u) != 0u) r.z = dot(row(first + 2u), p);
    return r;
}

vec3 coord(Vertex v, int i, vec3 position, vec3 before[kCoords]) {
    uint source = coord_source(uint(i)), kind = bits(source, 4, 3);
    if (kind == 1u) {  // moved by the direction of a light
        int light = int(bits(source, 15, 3)), from = int(bits(source, 12, 3));
        vec3 r = from < i ? before[from] : vec3(0.0, 0.0, 1.0);
        if (!has(3u)) return r;
        vec3 to = unit(light_three(light, 10) - position);
        uint at = place(3u);
        vec3 t = three(v, at), b = three(v, at + 3u);
        vec3 r0 = row(v.normal).xyz, r1 = row(v.normal + 1u).xyz, r2 = row(v.normal + 2u).xyz;
        return r + vec3(dot(to, vec3(dot(r0, t), dot(r1, t), dot(r2, t))), dot(to, vec3(dot(r0, b), dot(r1, b), dot(r2, b))), 0.0);
    }
    if (kind != 0u) return vec3(colors[kind == 2u ? 0 : 1].xy / 255.0, 1.0);
    vec3 r = regular_coord(v, i, i);
    if (second_matrices()) {
        vec4 p = vec4(normalized(i) ? unit(r) : r, 1.0);
        uint first = state_word(kSecondRows + i);
        r = vec3(dot(row(first), p), dot(row(first + 1u), p), dot(row(first + 2u), p));
    }
    if (r.z == 0.0) r.xy = clamp(r.xy / 2.0, -1.0, 1.0);  // what the chip does then
    return r;
}

const float kWidenedCoord[8] = float[](0.0, 1.0 / 16.0, 1.0 / 8.0, 1.0 / 4.0, 1.0 / 2.0, 1.0, 1.0, 1.0);

void main() {
    uint index = uint(gl_VertexIndex);
    vec2 side = vec2(0.0), wider = vec2(0.0);  // of a line or a point: from its middle, in pixels of the game; how the coordinates grow
    uint wide_bit = 0u;
    vec2 other_end = vec2(0.0);
    if (topology() != 0u) {
        // six vertices for each quad: corners 0 1 2, 2 1 3
        int corner = int[](0, 1, 2, 2, 1, 3)[gl_VertexIndex % 6];
        uint quad = uint(gl_VertexIndex) / 6u, first = draw.tables.x + draw.call.x;
        uint sizes;
        if (topology() == kLines) {
            first += quad * 2u;
            uint a = tables.words[first], b = tables.words[first + 1u];
            index = corner < 2 ? a : b;
            Vertex va = fetch(a), vb = fetch(b);
            vec4 pa = clip_position(view_position(va)), pb = clip_position(view_position(vb));
            vec2 d = (pb.xy / pb.w - pa.xy / pa.w) * draw.screen.xy;
            sizes = state_word(kLineAndPointSize);
            // the ends of a line are straight up and down, or level
            vec2 across = abs(d.x) > abs(d.y) ? vec2(0.0, d.x > 0.0 ? -1.0 : 1.0) : vec2(d.y > 0.0 ? 1.0 : -1.0, 0.0);
            bool far = (corner & 1) != 0;
            side = (far ? -across : across) * float(bits(sizes, 0, 8)) / 12.0;
            wider = vec2(far ? kWidenedCoord[bits(sizes, 16, 3)] : 0.0, 0.0);
            wide_bit = 1u << 18;
        } else {
            index = tables.words[first + quad];
            sizes = state_word(kLineAndPointSize);
            vec2 at = vec2(corner & 1, corner >> 1);
            side = (at * 2.0 - 1.0) * float(bits(sizes, 8, 8)) / 12.0;
            wider = at * kWidenedCoord[bits(sizes, 19, 3)];
            wide_bit = 1u << 19;
        }
    }
    Vertex v = fetch(index);
    vec3 position = view_position(v);
    precise vec4 clip = clip_position(position);
    if (topology() != 0u) clip.xy += side / draw.screen.xy * clip.w;
    clip.xy = clip.xy * draw.fit.xy + clip.w * draw.fit.zw;
    gl_Position = clip;

    vec3 normal = vec3(0.0);
    if (v.normal != kNone && has(2u)) {
        vec3 n = three(v, place(2u));
        normal = unit(vec3(dot(row(v.normal).xyz, n), dot(row(v.normal + 1u).xyz, n), dot(row(v.normal + 2u).xyz, n)));
    }
    colors[0] = color_count() > 0u ? color(v, 0, position, normal) : vec4(0.0);
    colors[1] = color_count() > 1u ? color(v, 1, position, normal) : vec4(0.0);

    vec3 made[kCoords];  // coord() looks only at those before its own
#define COORD(i) \
    if (coord_count() > uint(i)) { \
        made[i] = coord(v, i, position, made); \
        uint s = state_word(kCoordScale + 2 * i), t = state_word(kCoordScale + 2 * i + 1); \
        vec2 scale = vec2(bits(s, 0, 16), bits(t, 0, 16)) + 1.0; \
        coords[i] = vec3(made[i].xy * scale, made[i].z); \
        if ((s & wide_bit) != 0u) coords[i].xy += wider * scale; \
    } else coords[i] = vec3(0.0);
#if defined LAYERS
    // one coordinate: that of the draw, or with the rows of each layer
    COORD(0)
    vec2 layer_scale = vec2(bits(state_word(kCoordScale), 0, 16), bits(state_word(kCoordScale + 1), 0, 16)) + 1.0;
#define LAYER(i) coords[i] = layers_moved() && layer_count() > uint(i) ? vec3(regular_coord(v, 0, i).xy * layer_scale, 1.0) : vec3(0.0);
    LAYER(1) LAYER(2) LAYER(3) LAYER(4) LAYER(5) LAYER(6) LAYER(7)
    if (in_steps(0u)) {
        for (int i = 0; i < 8; ++i) coords[i].xy *= draw.texture_steps[0].x;
    }
#elif defined FAST
    COORD(0) COORD(1)
#ifndef SMALL
    COORD(2) COORD(3) COORD(4) COORD(5) COORD(6) COORD(7)
#endif
#ifdef FAST
    if (in_steps(0u)) coords[0].xy *= draw.texture_steps[stepped_texture(0u)].x;
    if (in_steps(1u)) coords[1].xy *= draw.texture_steps[stepped_texture(1u)].x;
#endif
#else
    for (int i = 0; i < 8; ++i) COORD(i)
#endif
    if (is_short_way()) colors[0] /= 255.0, colors[1] /= 255.0;
}
