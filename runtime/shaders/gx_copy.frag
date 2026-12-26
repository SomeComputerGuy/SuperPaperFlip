#version 450
// The copy of the picture memory to the display: the chip mixes each row with its neighbours and applies a gamma.
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(push_constant) uniform Copy {
    ivec2 origin;   // of the copied part
    int above, below;  // rows to the neighbours; 0: no filter
    int first_row, last_row;
    float gamma;    // 1 / gamma
    float weights[3];  // above, here, below; in 64ths
} copy;
layout(location = 0) out vec4 color;
vec3 pixel(ivec2 at) { return floor(texelFetch(picture, ivec2(at.x, clamp(at.y, copy.first_row, copy.last_row)), 0).rgb * 255.0 + 0.5); }
void main() {
    ivec2 at = copy.origin + ivec2(gl_FragCoord.xy);
    vec3 c = pixel(at) * copy.weights[1];
    if (copy.above != 0) c += pixel(at - ivec2(0, copy.above)) * copy.weights[0] + pixel(at + ivec2(0, copy.below)) * copy.weights[2];
    c = min(floor(c / 64.0), 255.0) / 255.0;
    if (copy.gamma != 1.0) c = pow(c, vec3(copy.gamma));
    color = vec4(c, 1.0);
}
