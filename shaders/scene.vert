#version 450
// Renderer Phase 1: mesh tinh nen (pos snorm16, normal oct, uv f16) + instance matrix (binding 1, per-instance).
// set0 frame. Instance = world * dequant (hang 0..2) + ma tran normal (hang 0..2).
layout(location = 0) in vec4 inPos;        // RGBA16_SNORM (xyz)
layout(location = 1) in vec2 inNormalOct;  // RG16_SNORM
layout(location = 2) in vec2 inUv;         // RG16_FLOAT
layout(location = 3) in vec4 inWorld0;
layout(location = 4) in vec4 inWorld1;
layout(location = 5) in vec4 inWorld2;
layout(location = 6) in vec4 inNormal0;
layout(location = 7) in vec4 inNormal1;
layout(location = 8) in vec4 inNormal2;

layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 cameraPos; // xyz
    vec4 lightDir;  // xyz = huong toi nguon sang (world), w = cuong do
    vec4 skyColor;  // rgb ambient tren, w = ambient scale
    vec4 groundColor; // rgb ambient duoi
    vec4 params;    // x = time
} frame;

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
    vec3 world = vec3(dot(inWorld0, p), dot(inWorld1, p), dot(inWorld2, p));
    gl_Position = frame.viewProj * vec4(world, 1.0);
    if (inNormal0.w > 0.5) {
        gl_Position.z = 0.0; // sky: xa vo cuc (reverse-Z), vuot qua depth test GreaterEqual voi clear 0
    }
    vec3 n = decodeOct(inNormalOct);
    vNormal = vec3(dot(inNormal0.xyz, n), dot(inNormal1.xyz, n), dot(inNormal2.xyz, n));
    vUv = inUv;
    vWorldPos = world;
    vDebug = vec2(inNormal1.w, inNormal2.w);
}
