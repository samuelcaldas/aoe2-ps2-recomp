#version 450
// GS guest-logical pixels (640x448) -> NDC. Vertices carry premultiplied-free RGBA8 colour.
layout(location=0) in vec2 aPos;
layout(location=1) in vec4 aColor;
layout(location=0) out vec4 vColor;
void main()
{
    vec2 ndc = vec2(aPos.x * (2.0 / 640.0) - 1.0, 1.0 - aPos.y * (2.0 / 448.0));
    gl_Position = vec4(ndc, 0.0, 1.0);
    vColor = aColor;
}
