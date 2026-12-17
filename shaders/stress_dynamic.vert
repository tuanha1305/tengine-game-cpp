#version 450
// Sample 03 mode "dynamic": 1 draw / object, transform lay tu dynamic UBO (set3) theo offset.
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;

layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 lightDir;
} frame;

layout(set = 3, binding = 0) uniform ObjectData {
    vec4 row0; // float3x4 world: 3 hang, p' = M * [x y z 1]
    vec4 row1;
    vec4 row2;
    vec4 color;
} object;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec4 vColor;

void main() {
    vec4 p = vec4(inPos, 1.0);
    vec3 world = vec3(dot(object.row0, p), dot(object.row1, p), dot(object.row2, p));
    gl_Position = frame.viewProj * vec4(world, 1.0);
    vec4 n = vec4(inNormal, 0.0);
    vNormal = vec3(dot(object.row0, n), dot(object.row1, n), dot(object.row2, n)); // scale deu
    vColor = object.color;
}
