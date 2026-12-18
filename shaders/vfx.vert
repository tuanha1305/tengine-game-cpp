#version 450
// VFX (te::vfx) quad: dinh world da dung tren CPU (billboard/stretched/trail). soft < 0 = additive (alpha ghi 0).
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec4 inColor;
layout(location = 3) in float inSoft; // |soft| = khoang cach mo (m); dau am = additive

layout(set = 0, binding = 0) uniform VfxFrame {
    mat4 viewProj;   // preRotation * proj * view
    vec4 params;     // x = near (reverse-Z vo han: z_view = near / depth), y = 1: co depth scene, z/w = 1/w, 1/h cua RT depth
} frame;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;
layout(location = 2) out vec2 vSoftDepth; // x = soft (co dau), y = z view (w clip)

void main() {
    vec4 clip = frame.viewProj * vec4(inPos, 1.0);
    gl_Position = clip;
    vUv = inUv;
    vColor = inColor;
    vSoftDepth = vec2(inSoft, clip.w);
}
