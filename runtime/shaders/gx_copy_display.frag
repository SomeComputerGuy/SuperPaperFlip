#version 450
#extension GL_GOOGLE_include_directive : require
// gx_copy.frag for the most usual copy to the display, of colours without gamma: a small chip does it in a fraction of the time.
#include "gx_copy.glsl"
layout(location = 0) out vec4 color;

vec3 row(ivec2 at, int step) { return texelFetch(picture, ivec2(at.x, clamp(at.y + step, copy.first_row, copy.last.y)), 0).rgb; }

void main() {
    ivec2 at = copy.origin + ivec2(gl_FragCoord.xy);
    at.x = min(at.x, copy.last.x);
    vec3 sum = row(at, 0) * copy.weights.y;
    if (copy.row_step != 0) sum += row(at, -copy.row_step) * copy.weights.x + row(at, copy.row_step) * copy.weights.z;
    // The colours are whole numbers of 255ths, so the sum is one of 64ths of them: a little more never reaches the next.
    color = vec4(floor(sum * (255.0 / 64.0) + 1.0 / 128.0) / 255.0, 1.0);
}
