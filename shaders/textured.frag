#version 450
layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 lightDir;
    vec4 timeParams;
} frame;

layout(set = 1, binding = 0) uniform texture2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler uSampler;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec2 vUv;
layout(location = 2) in vec4 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 n = normalize(vNormal);
    float ndl = max(dot(n, normalize(frame.lightDir.xyz)), 0.0);
    vec3 albedo = texture(sampler2D(uAlbedo, uSampler), vUv).rgb * vColor.rgb;
    vec3 lit = albedo * (frame.lightDir.w + (1.0 - frame.lightDir.w) * ndl);
    outColor = vec4(lit, 1.0);
}
