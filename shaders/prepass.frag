#version 450
// Depth prepass cho material alpha test trong pass chinh (sau opaque): chi ghi depth cua texel qua cutoff (1 tap),
// pass mau sau do ve lai voi depth EQUAL -> moi pixel la chi shade day du 1 lan. Vertex: scene.vert (vUv o location 1).
layout(set = 1, binding = 0) uniform texture2D uBaseColor;
layout(set = 1, binding = 1) uniform sampler uSampler;
layout(set = 1, binding = 2) uniform MaterialData {
    vec4 baseColor;
    vec4 params; // x = alpha cutoff (0 = khong test), z = khong co texture
    vec4 tiling;
} material;

layout(location = 1) in vec2 vUv;
layout(location = 0) out vec4 outColor; // write mask 0 (pipeline), chi de khop attachment

void main() {
    if (material.params.x > 0.0) {
        float a = (material.params.z > 0.5 ? 1.0 : texture(sampler2D(uBaseColor, uSampler), vUv).a) * material.baseColor.a;
        if (a < material.params.x) {
            discard;
        }
    }
    outColor = vec4(0.0);
}
