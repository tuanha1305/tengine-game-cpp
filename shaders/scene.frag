#version 450
// Lambert wrap + ambient hemisphere, alpha test theo material UBO, xuat sRGB (swapchain UNORM).
layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 lightDir;
    vec4 skyColor;
    vec4 groundColor;
    vec4 params;
} frame;

layout(set = 1, binding = 0) uniform texture2D uBaseColor;
layout(set = 1, binding = 1) uniform sampler uSampler;
layout(set = 1, binding = 2) uniform MaterialData {
    vec4 baseColor;
    vec4 params; // x = alpha cutoff (0 = khong test), y = unlit (1), z = khong co texture (1), w = splat (1)
    vec4 tiling; // splat: so lan lap UV moi lop
} material;
layout(set = 1, binding = 3) uniform texture2D uLayer0;
layout(set = 1, binding = 4) uniform texture2D uLayer1;
layout(set = 1, binding = 5) uniform texture2D uLayer2;
layout(set = 1, binding = 6) uniform texture2D uLayer3;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec2 vUv;
layout(location = 2) in vec3 vWorldPos;
layout(location = 0) out vec4 outColor;

vec3 linearToSrgb(vec3 c) {
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

void main() {
    vec4 tex = material.params.z > 0.5 ? vec4(1.0) : texture(sampler2D(uBaseColor, uSampler), vUv);
    if (material.params.w > 0.5) { // terrain splat: tex = control map (trong so 4 lop)
        vec4 w = tex;
        float sum = max(w.r + w.g + w.b + w.a, 1e-4);
        vec3 c = texture(sampler2D(uLayer0, uSampler), vUv * material.tiling.x).rgb * w.r +
                 texture(sampler2D(uLayer1, uSampler), vUv * material.tiling.y).rgb * w.g +
                 texture(sampler2D(uLayer2, uSampler), vUv * material.tiling.z).rgb * w.b +
                 texture(sampler2D(uLayer3, uSampler), vUv * material.tiling.w).rgb * w.a;
        tex = vec4(c / sum, 1.0);
    }
    vec4 albedo = tex * material.baseColor;
    if (material.params.x > 0.0 && albedo.a < material.params.x) {
        discard;
    }
    vec3 color;
    if (material.params.y > 0.5) {
        color = albedo.rgb;
    } else {
        vec3 n = normalize(vNormal);
        if (!gl_FrontFacing) {
            n = -n;
        }
        float ndl = dot(n, normalize(frame.lightDir.xyz));
        float wrap = clamp(ndl * 0.5 + 0.5, 0.0, 1.0); // half-lambert (NPR-ish)
        wrap *= wrap;
        vec3 hemi = mix(frame.groundColor.rgb, frame.skyColor.rgb, n.y * 0.5 + 0.5) * frame.skyColor.w;
        color = albedo.rgb * (hemi + frame.lightDir.w * wrap);
    }
    outColor = vec4(linearToSrgb(color), albedo.a);
}
