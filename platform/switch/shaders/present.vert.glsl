#version 440 core
// Fullscreen quad as a triangle strip from gl_VertexID (no vertex buffer).
// Frame row 0 is the top of the picture, so V is flipped.
layout(location = 0) out vec2 vUv;

void main()
{
    vec2 pos = vec2(float(gl_VertexID & 1) * 2.0 - 1.0, float(gl_VertexID >> 1) * 2.0 - 1.0);
    vUv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5);
    gl_Position = vec4(pos, 0.0, 1.0);
}
