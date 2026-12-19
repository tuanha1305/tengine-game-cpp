#version 450
// VFX ubershader (te::vfx): texture x mau; additive (soft < 0) -> alpha 0; blend chung (One, OneMinusSrcAlpha) voi
// mau premultiplied. Co depth scene (params.y = 1, pass half-res): depth test tay + soft particle theo |soft|.
layout(set = 0, binding = 0) uniform VfxFrame {
    mat4 viewProj;
    vec4 params; // x = near, y = co depth, z/w = 1/w, 1/h cua texture depth
} frame;
layout(set = 1, binding = 0) uniform texture2D uTex;
layout(set = 1, binding = 1) uniform sampler uSampler;
layout(set = 2, binding = 0) uniform texture2D uDepth; // D32 (reverse-Z) hoac R32F gia 0 khi khong co
layout(set = 2, binding = 1) uniform sampler uDepthSampler;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;
layout(location = 2) in vec2 vSoftDepth;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 t = texture(sampler2D(uTex, uSampler), vUv);
    vec4 c = vColor * t;
    float soft = vSoftDepth.x;
    float fade = 1.0;
    if (frame.params.y > 0.5 && abs(soft) < 1e5) { // |soft| >= 1e5: node NoDepth (khong depth test, khong soft)
        vec2 uv = gl_FragCoord.xy * frame.params.zw;
        float d = texture(sampler2D(uDepth, uDepthSampler), uv).r; // reverse-Z: 0 = vo cuc
        float sceneZ = d > 1e-7 ? frame.params.x / d : 1e9;
        float dz = sceneZ - vSoftDepth.y;
        if (dz < -0.001) discard; // sau be mat
        float s = abs(soft);
        if (s > 1e-4) fade = clamp(dz / s, 0.0, 1.0);
    }
    c.a *= fade;
    if (soft < 0.0) {
        outColor = vec4(c.rgb * c.a, 0.0);
    } else {
        outColor = vec4(c.rgb * c.a, c.a);
    }
}
