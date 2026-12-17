#version 450
// Sample 03: lambert mau phang, dung chung cho 3 mode.
layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 lightDir; // xyz = huong toi nguon sang, w = ambient
} frame;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    float ndl = max(dot(normalize(vNormal), normalize(frame.lightDir.xyz)), 0.0);
    outColor = vec4(vColor.rgb * (frame.lightDir.w + (1.0 - frame.lightDir.w) * ndl), 1.0);
}
