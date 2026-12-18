#version 450
// Renderer Phase 2: scene.vert + GPU skinning. Vertex them joints (RGBA8_UINT) + weights (RGBA8_UNORM); set2 = palette
// (kSkeletonMaxJoints x 3 hang vec4, dynamic offset moi instance). Instance world chi la dequant (palette da gom world).
layout(location = 0) in vec4 inPos;        // RGBA16_SNORM (xyz)
layout(location = 1) in vec2 inNormalOct;  // RG16_SNORM
layout(location = 2) in vec2 inUv;         // RG16_FLOAT
layout(location = 3) in vec4 inWorld0;
layout(location = 4) in vec4 inWorld1;
layout(location = 5) in vec4 inWorld2;
layout(location = 6) in vec4 inNormal0;
layout(location = 7) in vec4 inNormal1;
layout(location = 8) in vec4 inNormal2;
layout(location = 9) in uvec4 inJoints;    // RGBA8_UINT
layout(location = 10) in vec4 inWeights;   // RGBA8_UNORM (tong = 1)

layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 lightDir;
    vec4 skyColor;
    vec4 groundColor;
    vec4 params;
} frame;

layout(set = 2, binding = 0) uniform SkinData {
    vec4 bones[480]; // 160 joint x 3 hang (world * model * inverseBind)
} skin;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec2 vUv;
layout(location = 2) out vec3 vWorldPos;
layout(location = 3) flat out vec2 vDebug; // x = lod (inNormal1.w), y = hlod (inNormal2.w)

vec3 decodeOct(vec2 e) {
    vec3 n = vec3(e.xy, 1.0 - abs(e.x) - abs(e.y));
    float t = max(-n.z, 0.0);
    n.x += n.x >= 0.0 ? -t : t;
    n.y += n.y >= 0.0 ? -t : t;
    return normalize(n);
}

void main() {
    vec4 p = vec4(inPos.xyz, 1.0);
    vec4 bind = vec4(dot(inWorld0, p), dot(inWorld1, p), dot(inWorld2, p), 1.0); // dequant -> bind pose
    vec3 n0 = decodeOct(inNormalOct);
    vec3 nb = vec3(dot(inNormal0.xyz, n0), dot(inNormal1.xyz, n0), dot(inNormal2.xyz, n0));
    vec3 world = vec3(0.0);
    vec3 n = vec3(0.0);
    for (int k = 0; k < 4; ++k) {
        float w = inWeights[k];
        if (w > 0.0) {
            int b = int(inJoints[k]) * 3;
            vec4 r0 = skin.bones[b], r1 = skin.bones[b + 1], r2 = skin.bones[b + 2];
            world += w * vec3(dot(r0, bind), dot(r1, bind), dot(r2, bind));
            n += w * vec3(dot(r0.xyz, nb), dot(r1.xyz, nb), dot(r2.xyz, nb));
        }
    }
    gl_Position = frame.viewProj * vec4(world, 1.0);
    vNormal = n;
    vUv = inUv;
    vWorldPos = world;
    vDebug = vec2(inNormal1.w, inNormal2.w);
}
