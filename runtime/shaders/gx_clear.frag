#version 450
// Clears only the colour or only the alpha of the picture memory: the pipeline writes no more.
layout(push_constant) uniform Clear { vec4 value; } clear;
layout(location = 0) out vec4 color;
void main() { color = clear.value; }
