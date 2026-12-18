#version 450
// Editor (te::editor ImGui): mau dinh x texture RGBA8 (atlas font / anh). Blend alpha thang, khong depth.
layout(set = 1, binding = 0) uniform texture2D uTex;
layout(set = 1, binding = 1) uniform sampler uSampler;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    outColor = vColor * texture(sampler2D(uTex, uSampler), vUv);
}
