#version 450
// VFX (te::vfx) mesh particle: vertex mesh cook (pos RGBA16_SNORM, uv RG16F) + instance (ma tran 3x4 da gom dequant,
// mau, uv offset, soft).
layout(location = 0) in vec4 inPos;      // snorm xyz, w = 0
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec4 inRow0;     // instance
layout(location = 3) in vec4 inRow1;
layout(location = 4) in vec4 inRow2;
layout(location = 5) in vec4 inColor;
layout(location = 6) in vec3 inUvSoft;   // xy = uv offset, z = soft (co dau)

layout(set = 0, binding = 0) uniform VfxFrame {
    mat4 viewProj;
    vec4 params;
} frame;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;
layout(location = 2) out vec2 vSoftDepth;

void main() {
    vec4 p = vec4(inPos.xyz, 1.0);
    vec3 world = vec3(dot(inRow0, p), dot(inRow1, p), dot(inRow2, p));
    vec4 clip = frame.viewProj * vec4(world, 1.0);
    gl_Position = clip;
    vUv = inUv + inUvSoft.xy;
    vColor = inColor;
    vSoftDepth = vec2(inUvSoft.z, clip.w);
}
