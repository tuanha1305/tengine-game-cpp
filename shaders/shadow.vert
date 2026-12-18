#version 450
// Pass bong (depth-only): mesh tinh, instance nhu scene.vert (binding 1, cung InstanceData), set0 = ShadowData (dynamic
// offset moi cascade). Depth chuan [0,1] (gan = 0), khong reverse.
layout(location = 0) in vec4 inPos;        // RGBA16_SNORM (xyz)
layout(location = 2) in vec2 inUv;         // RG16_FLOAT (alpha test)
layout(location = 3) in vec4 inWorld0;
layout(location = 4) in vec4 inWorld1;
layout(location = 5) in vec4 inWorld2;

layout(set = 0, binding = 0) uniform ShadowData {
    mat4 viewProj;
} shadowCam;

layout(location = 0) out vec2 vUv;

void main() {
    vec4 p = vec4(inPos.xyz, 1.0);
    vec3 world = vec3(dot(inWorld0, p), dot(inWorld1, p), dot(inWorld2, p));
    gl_Position = shadowCam.viewProj * vec4(world, 1.0);
    vUv = inUv;
}
