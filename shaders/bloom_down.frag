#version 450
// Bloom buoc 1 (lacduong post.js "down"): doc anh scene (sRGB) -> linear, 3x3 tap cach 1.22 px nguon, lay phan sang > 0.71,
// ghi vao RT 1/4 canh (gia tri linear, khong ma hoa). Dung chung layout voi bloom_composite (uGlow khong doc o day).
layout(set = 0, binding = 0) uniform texture2D uTex;
layout(set = 0, binding = 1) uniform sampler uSampler;
layout(set = 0, binding = 2) uniform texture2D uGlow;
layout(set = 0, binding = 3) uniform PostData {
    vec4 px;     // xy = 1 / kich thuoc anh scene
    vec4 params; // x = cuong do bloom (0 = tat), y = vignette (1 bat)
} post;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));
}

void main() {
    vec3 sum = vec3(0.0);
    for (int i = -1; i <= 1; ++i) {
        for (int j = -1; j <= 1; ++j) {
            vec3 c = srgbToLinear(texture(sampler2D(uTex, uSampler), vUv + vec2(float(i), float(j)) * post.px.xy * 1.22).rgb);
            sum += max(c - 0.71, vec3(0.0));
        }
    }
    outColor = vec4(sum / 9.0, 1.0);
}
