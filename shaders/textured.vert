#version 450
// Sample 02: mesh co texture + lambert. set0 frame, set1 material, set3 object (dynamic).
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in vec4 inColor;

layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 lightDir;   // xyz = huong toi nguon sang (world), w = ambient
    vec4 timeParams; // x = time
} frame;

layout(set = 3, binding = 0) uniform ObjectData {
    mat4 model;
} object;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec2 vUv;
layout(location = 2) out vec4 vColor;

void main() {
    vec4 world = object.model * vec4(inPos, 1.0);
    gl_Position = frame.viewProj * world;
    vNormal = mat3(object.model) * inNormal; // scale deu
    vUv = inUv;
    vColor = inColor;
}
