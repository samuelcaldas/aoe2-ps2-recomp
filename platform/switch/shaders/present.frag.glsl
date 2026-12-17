#version 440 core
// Samples the CPU GS shadow frame. Texture 0 is bound with dkMakeTextureHandle(0, 0).
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;
layout(binding = 0) uniform sampler2D uFrame;

void main()
{
    oColor = texture(uFrame, vUv);
}
