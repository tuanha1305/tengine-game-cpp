#version 450
// Ghep anh scene + bloom (lacduong post.js "composite"): glow 1/4 canh lay 17 tap (tam .22 + 8 huong x 2 vong 6/14 px),
// cong vao mau linear theo power (.34 + night*.72), ma hoa sRGB, vignette 1 - .045*r^2. Khong LUT grade (chua co du lieu).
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
vec3 linearToSrgb(vec3 c) {
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

void main() {
    vec3 c = srgbToLinear(texture(sampler2D(uTex, uSampler), vUv).rgb);
    if (post.params.x > 0.0) {
        vec3 g = texture(sampler2D(uGlow, uSampler), vUv).rgb * 0.22;
        for (int i = 0; i < 8; ++i) {
            float a = float(i) * 0.7854;
            vec2 stepUv = vec2(cos(a), sin(a)) * post.px.xy;
            g += texture(sampler2D(uGlow, uSampler), vUv + stepUv * 6.0).rgb * 0.066;
            g += texture(sampler2D(uGlow, uSampler), vUv + stepUv * 14.0).rgb * 0.0315;
        }
        c += g * post.params.x;
    }
    vec3 rgb = linearToSrgb(clamp(c, 0.0, 1.0));
    vec2 xy = 2.0 * vUv - 1.0;
    rgb *= 1.0 - 0.045 * dot(xy, xy) * post.params.y;
    outColor = vec4(rgb, 1.0);
}
