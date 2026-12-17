#version 450
// Sample 03 mode "instanced"/"indirect": transform tu per-instance vertex buffer (binding 1).
// Dung vertex attribute thay vi SSBO de GLES3 cung chay duoc.
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inRow0;
layout(location = 3) in vec4 inRow1;
layout(location = 4) in vec4 inRow2;
layout(location = 5) in vec4 inColor;

layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 lightDir;
} frame;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec4 vColor;

void main() {
    vec4 p = vec4(inPos, 1.0);
    vec3 world = vec3(dot(inRow0, p), dot(inRow1, p), dot(inRow2, p));
    gl_Position = frame.viewProj * vec4(world, 1.0);
    vec4 n = vec4(inNormal, 0.0);
    vNormal = vec3(dot(inRow0, n), dot(inRow1, n), dot(inRow2, n));
    vColor = inColor;
}
