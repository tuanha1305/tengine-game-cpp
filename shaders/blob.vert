#version 450
// Bong blob (tier Low): quad nam ngang duoi chan skin instance, 6 dinh tu gl_VertexIndex, instance = (tam xyz, ban kinh).
layout(location = 0) in vec4 inBlob; // xyz tam (chan), w ban kinh

layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 lightDir;
    vec4 skyColor;
    vec4 groundColor;
    vec4 params;
    mat4 staticViewProj;
    mat4 shadowViewProj0;
    mat4 shadowViewProj1;
    vec4 shadowParams;
    vec4 staticParams;
    vec4 shadowMisc;
    vec4 frameMisc;       // x = MSAA alpha-to-coverage (1), y = terrain 2 tap chong lap (1), z = mat do suong, w = suong bat dau (m)
    vec4 fogColor;        // rgb = mau suong (linear), w = exposure tonemap ACES (0 = khong tonemap)
    vec4 quality;         // x = bong tinh 1 tap (1; 0 = PCF 2x2 4 tap), y = terrain xa chi lop troi (m, 0 = tat), zw = du phong
} frame;

layout(location = 0) out vec2 vUv; // [-1,1]^2

void main() {
    int i = gl_VertexIndex;
    // 0,1,2 / 2,1,3 -> (-1,-1) (1,-1) (-1,1) (1,1)
    int k = i < 3 ? i : (i == 3 ? 2 : (i == 4 ? 1 : 3));
    vec2 c = vec2((k & 1) == 1 ? 1.0 : -1.0, (k & 2) == 2 ? 1.0 : -1.0);
    vUv = c;
    vec3 world = inBlob.xyz + vec3(c.x * inBlob.w, 0.03, c.y * inBlob.w);
    gl_Position = frame.viewProj * vec4(world, 1.0);
}
