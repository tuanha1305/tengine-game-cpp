#version 450
// Copy texture (loc bilinear) ra man hinh; mau da o dang sRGB (format swapchain) nen khong doi.
layout(set = 0, binding = 0) uniform texture2D uTex;
layout(set = 0, binding = 1) uniform sampler uSampler;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    outColor = vec4(texture(sampler2D(uTex, uSampler), vUv).rgb, 1.0);
}
