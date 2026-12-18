#version 450
// Lambert wrap + ambient hemisphere, alpha test theo material UBO, xuat sRGB (swapchain UNORM).
layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 lightDir;
    vec4 skyColor;
    vec4 groundColor;
    vec4 params;    // x = time, y = debug view (0 tat, 1 normal, 2 albedo, 3 uv, 4 chi anh sang, 5 LOD, 6 HLOD)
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
layout(location = 3) flat in vec2 vDebug; // x = lod, y = hlod proxy (1)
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
    if (frame.params.y > 0.5) {
        int view = int(frame.params.y + 0.5);
        vec3 n = normalize(vNormal);
        if (view == 1) {
            color = n * 0.5 + 0.5;
        } else if (view == 2) {
            color = albedo.rgb;
        } else if (view == 3) {
            color = vec3(fract(vUv), 0.0);
        } else if (view == 4) {
            float ndl = clamp(dot(n, normalize(frame.lightDir.xyz)) * 0.5 + 0.5, 0.0, 1.0);
            vec3 hemi = mix(frame.groundColor.rgb, frame.skyColor.rgb, n.y * 0.5 + 0.5) * frame.skyColor.w;
            color = hemi + frame.lightDir.w * ndl * ndl;
        } else {
            float shade = 0.55 + 0.45 * clamp(dot(n, normalize(frame.lightDir.xyz)), 0.0, 1.0); // giu hinh khoi
            if (view == 5) {
                int lod = int(vDebug.x + 0.5);
                color = lod == 0 ? vec3(0.2, 0.9, 0.2) : lod == 1 ? vec3(0.9, 0.9, 0.2) : lod == 2 ? vec3(0.9, 0.5, 0.1) : vec3(0.9, 0.2, 0.2);
            } else {
                color = vDebug.y > 0.5 ? vec3(0.9, 0.2, 0.9) : vec3(0.3, 0.6, 0.9);
            }
            color *= shade;
        }
        outColor = vec4(color, albedo.a);
        return;
    }
    outColor = vec4(linearToSrgb(color), albedo.a);
}
