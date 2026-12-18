#version 450
// Pass bong: shadow.vert + GPU skinning (set2 palette nhu scene_skinned.vert).
layout(location = 0) in vec4 inPos;        // RGBA16_SNORM (xyz)
layout(location = 2) in vec2 inUv;
layout(location = 3) in vec4 inWorld0;
layout(location = 4) in vec4 inWorld1;
layout(location = 5) in vec4 inWorld2;
layout(location = 11) in uvec4 inJoints;   // RGBA8_UINT
layout(location = 12) in vec4 inWeights;   // RGBA8_UNORM

layout(set = 0, binding = 0) uniform ShadowData {
    mat4 viewProj;
} shadowCam;

layout(set = 2, binding = 0) uniform SkinData {
    vec4 bones[480];
} skin;

layout(location = 0) out vec2 vUv;

void main() {
    vec4 p = vec4(inPos.xyz, 1.0);
    vec4 bind = vec4(dot(inWorld0, p), dot(inWorld1, p), dot(inWorld2, p), 1.0);
    vec3 world = vec3(0.0);
    for (int k = 0; k < 4; ++k) {
        float w = inWeights[k];
        if (w > 0.0) {
            int b = int(inJoints[k]) * 3;
            world += w * vec3(dot(skin.bones[b], bind), dot(skin.bones[b + 1], bind), dot(skin.bones[b + 2], bind));
        }
    }
    gl_Position = shadowCam.viewProj * vec4(world, 1.0);
    vUv = inUv;
}
