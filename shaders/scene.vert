#version 450
// Renderer Phase 1: mesh tinh nen (pos snorm16, normal oct, uv f16 [+ uv1 f16] [+ color rgba8]) + instance matrix
// (binding 1, per-instance). set0 frame. Instance = world * dequant (hang 0..2) + ma tran normal (hang 0..2) + probe +
// lightmap ST. Mesh khong co uv1/color: pipeline tro attribute 13/14 vao offset hop le (uv0 / pos) - shader chi doc khi
// material co co lightmap / backdrop.
layout(location = 0) in vec4 inPos;        // RGBA16_SNORM (xyz)
layout(location = 1) in vec2 inNormalOct;  // RG16_SNORM
layout(location = 2) in vec2 inUv;         // RG16_FLOAT
layout(location = 3) in vec4 inWorld0;
layout(location = 4) in vec4 inWorld1;
layout(location = 5) in vec4 inWorld2;
layout(location = 6) in vec4 inNormal0;    // w = 1 sky (theo camera, depth xa), 2 backdrop (depth xa, co dinh)
layout(location = 7) in vec4 inNormal1;
layout(location = 8) in vec4 inNormal2;
layout(location = 9) in vec4 inProbe0;   // rgb ambient probe huong len, w = sky visibility
layout(location = 10) in vec4 inProbe1;  // rgb ambient probe huong xuong, w = co probe (1)
layout(location = 13) in vec2 inUv1;     // RG16_FLOAT (MeshFlag_HasUv1; lightmap)
layout(location = 14) in vec4 inColor;   // RGBA8_UNORM (MeshFlag_HasColor; backdrop)
layout(location = 15) in vec4 inLightST; // lightmap scale/offset cua instance (uv1 * xy + zw)

layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 cameraPos;   // xyz
    vec4 lightDir;    // xyz = huong toi nguon sang (world), w = cuong do
    vec4 skyColor;    // rgb ambient tren, w = ambient scale
    vec4 groundColor; // rgb ambient duoi
    vec4 params;      // x = time, y = debug view, z = che do bong dong (0 tat/blob, 1..2 so cascade), w = co bong tinh (1)
    mat4 staticViewProj;  // world -> clip bong tinh (bake)
    mat4 shadowViewProj0; // world -> clip cascade 0 (ortho, depth chuan [0,1], gan = 0)
    mat4 shadowViewProj1; // cascade 1
    vec4 shadowParams;    // x = 1/atlasW, y = 1/atlasH, z = normal offset c0 (m), w = normal offset c1 (m)
    vec4 staticParams;    // x = 1/W, y = 1/H, z = depth bias, w = normal offset (m)
    vec4 shadowMisc;      // x = do dam bong, y = so cascade, z = depth bias dong, w = dung probe (1)
    vec4 frameMisc;       // x = MSAA alpha-to-coverage (1), y = terrain 2 tap chong lap (1), z = mat do suong, w = suong bat dau (m)
    vec4 fogColor;        // rgb = mau suong (linear), w = exposure tonemap ACES (0 = khong tonemap)
    vec4 quality;         // x = bong tinh 1 tap (1; 0 = PCF 2x2 4 tap), y = terrain xa chi lop troi (m, 0 = tat), zw = du phong
    vec4 env0;            // che do env (ZoneEnv): x = bat (1), y = night 0..1, z = che do suong Unity (1 linear, 2 exp, 3 exp2), w = he so aerial
    vec4 env1;            // x = suong bat dau (m, linear), y = ket thuc, z = mat do, w = aerial bat (1)
    vec4 envSun;          // rgb mat troi (linear, da nhan cuong do), w = 0
    vec4 envAmbient;      // rgb ambient (linear)
    vec4 envHaze;         // rgb haze = nen troi + suong (linear)
    vec4 envTint;         // rgba tint lop nui nen (gia tri Unity, nhan trong gamma)
} frame;

layout(set = 1, binding = 2) uniform MaterialData {
    vec4 baseColor;
    vec4 params;  // x = alpha cutoff (0 = khong test), y = unlit (1), z = khong co texture (1), w = splat (1) / nuoc (2)
    vec4 tiling;  // splat: so lan lap UV moi lop; nuoc: x = chu ky song/m, y = toc do, z = bien do (m)
    vec4 params2; // x = lightmap (1), y = mask (1), z = glow (1), w = wind (1)
    vec4 params3; // x = backdrop (1), y = skybox (1), z = chieu sang 2 mat |n.l| (1), w = LightmapSpecular (1)
    vec4 params4; // LightmapSpecular: highlight rgb, w = fillPower
} material;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec2 vUv;
layout(location = 2) out vec3 vWorldPos;
layout(location = 3) flat out vec2 vDebug; // x = lod (inNormal1.w), y = hlod (inNormal2.w)
layout(location = 4) out vec3 vStatic;     // uv + depth trong ban do bong tinh
layout(location = 5) out vec3 vShadow0;    // clip cascade 0 (x, y trong [-1,1], z depth)
layout(location = 6) out vec3 vShadow1;    // clip cascade 1
layout(location = 7) flat out vec4 vProbe0;
layout(location = 8) flat out vec4 vProbe1;
layout(location = 9) out vec2 vUv1;        // lightmap: (uv1 * ST.xy + ST.zw), y da lat
layout(location = 10) out vec4 vColor;     // mau dinh (backdrop)

void shadowCoords(vec3 world, vec3 n, out vec3 st, out vec3 c0, out vec3 c1) {
    vec3 nn = normalize(n);
    vec4 s = frame.staticViewProj * vec4(world + nn * frame.staticParams.w, 1.0);
    st = vec3(s.x * 0.5 + 0.5, 0.5 - s.y * 0.5, s.z);
    if (frame.params.z < 0.5) { // khong CSM (tier Low): bo 2 phep nhan ma tran; z < 0 -> dynamicShadow tra 1
        c0 = vec3(0.0, 0.0, -1.0);
        c1 = c0;
        return;
    }
    c0 = (frame.shadowViewProj0 * vec4(world + nn * frame.shadowParams.z, 1.0)).xyz;
    c1 = (frame.shadowViewProj1 * vec4(world + nn * frame.shadowParams.w, 1.0)).xyz;
}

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
    if (material.params2.w > 0.5) {
        // Gio (map-render.js WIND): lac theo x, manh dan theo uv.y (goc la o uv.y = 0)
        world.x += 0.035 * sin(frame.params.x * 1.3 + world.x * 0.41 + world.z * 0.26) * clamp(inUv.y, 0.0, 1.0);
    }
    gl_Position = frame.viewProj * vec4(world, 1.0);
    if (inNormal0.w > 0.5) {
        gl_Position.z = 0.0; // sky/backdrop: xa vo cuc (reverse-Z), vuot qua depth test GreaterEqual voi clear 0
    }
    vec3 n = decodeOct(inNormalOct);
    vNormal = vec3(dot(inNormal0.xyz, n), dot(inNormal1.xyz, n), dot(inNormal2.xyz, n));
    vUv = inUv;
    vWorldPos = world;
    vDebug = vec2(inNormal1.w, inNormal2.w);
    shadowCoords(world, vNormal, vStatic, vShadow0, vShadow1);
    vProbe0 = inProbe0;
    vProbe1 = inProbe1;
    vec2 lm = inUv1 * inLightST.xy + inLightST.zw;
    vUv1 = vec2(lm.x, 1.0 - lm.y);
    vColor = inColor;
}
