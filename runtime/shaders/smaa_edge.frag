#version 450
#extension GL_GOOGLE_include_directive : require
#define SMAA_INCLUDE_VS 0
#include "smaa.glsl"
layout(set = 0, binding = 0) uniform sampler2D colorTex;
layout(location = 0) in vec2 at;
layout(location = 1) in vec4 offset[3];
layout(location = 0) out vec4 edges;
void main() { edges = vec4(SMAALumaEdgeDetectionPS(at, offset, colorTex), 0.0, 0.0); }
