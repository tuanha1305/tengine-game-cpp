#version 450
// Ghep RT half-res (premultiplied: rgb da nhan alpha, alpha = do che) len swapchain: blend (One, OneMinusSrcAlpha).
layout(set = 0, binding = 0) uniform texture2D uTex;
layout(set = 0, binding = 1) uniform sampler uSampler;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    outColor = texture(sampler2D(uTex, uSampler), vUv);
}
