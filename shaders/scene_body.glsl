// Than scene.frag / scene_opaque.frag (include). TE_OPAQUE: khong alpha test, khong discard.
// mediump cho mau/anh sang (RelaxedPrecision -> fp16 tren Adreno/Mali, 'mediump' trong GLSL ES); uv/world/bong giu highp.
// Lambert wrap + ambient hemisphere, alpha test theo material UBO, xuat sRGB (swapchain UNORM).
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
    vec4 quality;         // x = bong tinh 1 tap (1; 0 = PCF 2x2 4 tap), y = terrain xa chi lop troi, zw = nhom event A/B
    vec4 env0;            // che do env (ZoneEnv): x = bat (1), y = night 0..1, z = che do suong Unity (1 linear, 2 exp, 3 exp2), w = he so aerial
    vec4 env1;            // x = suong bat dau (m, linear), y = ket thuc, z = mat do, w = aerial bat (1)
    vec4 envSun;          // rgb mat troi (linear, da nhan cuong do), w = 0
    vec4 envAmbient;      // rgb ambient (linear), w = event blend
    vec4 envHaze;         // rgb haze = nen troi + suong (linear), w = tuyet
    vec4 envTint;         // rgba tint lop nui nen (gia tri Unity, nhan trong gamma)
} frame;
layout(set = 0, binding = 1) uniform texture2D uStaticShadow;     // RG8 hi/lo depth16 (bake); 1x1 (255,255) khi khong co
layout(set = 0, binding = 2) uniform sampler uStaticSampler;      // nearest, clamp
layout(set = 0, binding = 3) uniform texture2D uShadowAtlas;      // D32 cascade canh nhau
layout(set = 0, binding = 4) uniform samplerShadow uShadowSampler; // compare LessEqual, linear (PCF 2x2 phan cung)

layout(set = 1, binding = 0) uniform texture2D uBaseColor;
layout(set = 1, binding = 1) uniform sampler uSampler;
#include "scene_material.glsl"
layout(set = 1, binding = 3) uniform texture2D uLayer0;   // splat lop 0 | nuoc sau: waveA
layout(set = 1, binding = 4) uniform texture2D uLayer1;   // splat lop 1 | nuoc sau: waveB
layout(set = 1, binding = 5) uniform texture2D uLayer2;   // splat lop 2 | nuoc sau: bed (RG hi/lo depth16)
layout(set = 1, binding = 6) uniform texture2D uLayer3;
layout(set = 1, binding = 7) uniform texture2D uLightmap; // linear (MaterialFlag_Lightmap), white neu khong
layout(set = 1, binding = 8) uniform texture2D uMask;     // r = mask bong Unity
layout(set = 1, binding = 9) uniform texture2D uGlow;     // rgb phat sang ban dem
layout(set = 1, binding = 10) uniform texture2D uNightLit;  // lightmap dem (MaterialFlag_NightBake)
layout(set = 1, binding = 11) uniform texture2D uNightMask; // mask dem

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec2 vUv;
layout(location = 2) in vec3 vWorldPos;
layout(location = 3) flat in vec2 vDebug; // x = lod, y = hlod proxy (1)
layout(location = 4) in vec3 vStatic;
layout(location = 5) in vec3 vShadow0;
layout(location = 6) in vec3 vShadow1;
layout(location = 7) flat in vec4 vProbe0;
layout(location = 8) flat in vec4 vProbe1;
layout(location = 9) in vec2 vUv1;   // lightmap (da nhan ST, lat y)
layout(location = 10) in vec4 vColor; // mau dinh (backdrop)
layout(location = 0) out mediump vec4 outColor;

float staticDepth(vec2 uv) {
    vec2 hl = texture(sampler2D(uStaticShadow, uStaticSampler), uv).rg;
    return (hl.r * 255.0 * 256.0 + hl.g * 255.0) / 65535.0;
}

// Bong tinh (bake): PCF 2x2 thu cong tren depth16; ngoai ban do = sang.
float staticShadow(vec3 s) {
    if (frame.params.w < 0.5 || s.x < 0.0 || s.x > 1.0 || s.y < 0.0 || s.y > 1.0 || s.z > 1.0) {
        return 1.0;
    }
    float ref = s.z - frame.staticParams.z;
    if (frame.quality.x > 0.5) {
        return step(ref, staticDepth(s.xy)); // tier Low: 1 tap (texel gan nhat), tiet kiem 3 tap/pixel
    }
    vec2 ts = frame.staticParams.xy;
    vec2 g = s.xy / ts - 0.5;
    vec2 f = fract(g);
    vec2 base = (floor(g) + 0.5) * ts;
    float r00 = step(ref, staticDepth(base));
    float r10 = step(ref, staticDepth(base + vec2(ts.x, 0.0)));
    float r01 = step(ref, staticDepth(base + vec2(0.0, ts.y)));
    float r11 = step(ref, staticDepth(base + ts));
    return mix(mix(r00, r10, f.x), mix(r01, r11, f.x), f.y);
}

float cascadeTap(vec2 uv, float ref) {
    return texture(sampler2DShadow(uShadowAtlas, uShadowSampler), vec3(uv, ref));
}

// Bong dong (CSM): chon cascade dau tien chua diem, atlas canh nhau theo u; PCF 4 tap (moi tap 2x2 phan cung).
float dynamicShadow(vec3 c0, vec3 c1) {
    float count = frame.params.z;
    if (count < 0.5) {
        return 1.0;
    }
    vec3 c;
    float slot;
    if (abs(c0.x) < 0.99 && abs(c0.y) < 0.99 && c0.z > 0.0 && c0.z < 1.0) {
        c = c0;
        slot = 0.0;
    } else if (count > 1.5 && abs(c1.x) < 0.99 && abs(c1.y) < 0.99 && c1.z > 0.0 && c1.z < 1.0) {
        c = c1;
        slot = 1.0;
    } else {
        return 1.0;
    }
    vec2 uv = vec2((slot + c.x * 0.5 + 0.5) / count, 0.5 - c.y * 0.5);
    float ref = c.z - frame.shadowMisc.z;
    vec2 ts = frame.shadowParams.xy * 0.5;
    float r = cascadeTap(uv + vec2(-ts.x, -ts.y), ref) + cascadeTap(uv + vec2(ts.x, -ts.y), ref) +
              cascadeTap(uv + vec2(-ts.x, ts.y), ref) + cascadeTap(uv + vec2(ts.x, ts.y), ref);
    return r * 0.25;
}

mediump vec3 ambientOf(mediump vec3 n) {
    mediump float up = n.y * 0.5 + 0.5;
    if (frame.env0.x > 0.5) { // che do env: ambient phang cua profile, probe chi dieu bien (AO) khi co
        mediump vec3 a = frame.envAmbient.rgb;
        if (frame.shadowMisc.w > 0.5 && vProbe1.w > 0.5) a *= mix(vProbe1.rgb, vProbe0.rgb, up);
        return a;
    }
    mediump vec3 hemi = mix(frame.groundColor.rgb, frame.skyColor.rgb, up);
    if (frame.shadowMisc.w > 0.5 && vProbe1.w > 0.5) {
        hemi = mix(frame.groundColor.rgb * vProbe1.rgb, frame.skyColor.rgb * vProbe0.rgb, up);
    }
    return hemi * frame.skyColor.w;
}

// Suong che do env (lacduong map-mist.js sceneVisibility): luat Unity (linear/exp/exp2) theo khoang cach * he so aerial;
// camera tren cao (aerial): nen d sau 0.55 de tieu diem van ro.
mediump float envVisibility(float dist) {
    float depth = dist * frame.env0.w;
    float d = depth * frame.env1.z;
    if (frame.env1.w > 0.5 && d > 0.55) d = 0.55 + 0.74 * (1.0 - exp(-1.35135135 * (d - 0.55)));
    if (frame.env0.z < 1.5) { // linear
        if (frame.env1.z <= 0.0) return 1.0;
        return clamp((frame.env1.y - depth) / max(0.001, frame.env1.y - frame.env1.x), 0.0, 1.0);
    }
    if (frame.env0.z < 2.5) return exp(-d); // exp
    return exp(-d * d);                     // exp2
}

// Suong theo khoang cach: env -> tron haze theo luat Unity; mac dinh -> exp tu fogStart (r.fog tat -> mat do 0)
mediump vec3 fogMix(mediump vec3 c) {
    float dist = length(vWorldPos - frame.cameraPos.xyz);
    if (frame.env0.x > 0.5) {
        if (frame.frameMisc.z <= 0.0) return c; // r.fog tat
        return mix(frame.envHaze.rgb, c, envVisibility(dist));
    }
    float d = max(dist - frame.frameMisc.w, 0.0);
    return mix(c, frame.fogColor.rgb, 1.0 - exp(-d * frame.frameMisc.z));
}

mediump vec3 srgbToLinear(mediump vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));
}

mediump float sunVisibility() {
    mediump float s = min(staticShadow(vStatic), dynamicShadow(vShadow0, vShadow1));
    return 1.0 - frame.shadowMisc.x * (1.0 - s);
}

mediump vec3 linearToSrgb(mediump vec3 c) {
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Value noise 1 octave, smoothstep (chong lap terrain + bien thien macro theo world XZ)
float valueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), f.x), mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), f.x), f.y);
}

// Lop terrain: 1 tap, hoac 2 tap (uv goc + uv xoay 37 do, scale 0.71, lech) tron theo noise -> pha chu ky lap.
#define TE_LAYER(tex, uv, n) \
    (frame.frameMisc.y > 0.5 \
         ? mix(texture(sampler2D(tex, uSampler), (uv)).rgb, \
               texture(sampler2D(tex, uSampler), mat2(0.8, -0.6, 0.6, 0.8) * (uv) * 0.71 + vec2(0.37, 0.19)).rgb, (n)) \
         : texture(sampler2D(tex, uSampler), (uv)).rgb)

// ACES fitted (Narkowicz 2015)
mediump vec3 tonemapAces(mediump vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

#ifndef TE_OPAQUE
// Do cao song: 2 lop value noise troi nguoc chieu (world XZ -> khong can UV, khong lo noi mesh); tier Low
// (r.terrainDetail tat, frameMisc.y) chi 1 lop -> 3 thay vi 6 noise/pixel.
float waveHeight(vec2 p, float t) {
    float h = valueNoise(p + vec2(t, 0.37 * t));
    if (frame.frameMisc.y > 0.5) h = h * 0.65 + valueNoise(p * 2.3 + vec2(-0.6 * t, 0.8 * t)) * 0.35;
    return h;
}

// Quy uoc samplerCube, anh PNG top-first. Kep nua texel va lay mip 0 de khong loc sang o ben canh.
mediump vec3 waterReflection(highp vec3 d) {
    highp vec3 a = abs(d);
    highp vec2 tile, st;
    if (a.x >= a.y && a.x >= a.z) {
        tile = vec2(d.x > 0.0 ? 0.0 : 1.0, 0.0);
        st = vec2(d.x > 0.0 ? -d.z : d.z, -d.y) / a.x;
    } else if (a.y >= a.z) {
        tile = d.y > 0.0 ? vec2(2.0, 0.0) : vec2(0.0, 1.0);
        st = vec2(d.x, d.y > 0.0 ? d.z : -d.z) / a.y;
    } else {
        tile = vec2(d.z > 0.0 ? 1.0 : 2.0, 1.0);
        st = vec2(d.z > 0.0 ? d.x : -d.x, -d.y) / a.z;
    }
    const vec2 grid = vec2(3.0, 2.0);
    highp vec2 edge = 0.5 * grid / vec2(textureSize(sampler2D(uLayer3, uSampler), 0));
    highp vec2 uv = (tile + clamp(st * 0.5 + 0.5, edge, 1.0 - edge)) / grid;
    return textureLod(sampler2D(uLayer3, uSampler), uv, 0.0).rgb;
}

// Bed depth (nuoc do sau mau): RG hi/lo depth16, chi mip 0 (mip trung binh pha hong ma hi/lo), bilinear thu cong 4 tap.
float bedDepth16(highp vec2 uv) {
    vec2 hl = textureLod(sampler2D(uLayer2, uSampler), uv, 0.0).rg;
    return (hl.r * 255.0 * 256.0 + hl.g * 255.0) / 65535.0;
}
// Cao do day tai q (0..1 trong khung bed); z >= 0.9999 = khong co dat -> tra cao hon mat nuoc 1 m (loai pixel).
float bedBottom(highp vec2 q) {
    vec2 size = vec2(textureSize(sampler2D(uLayer2, uSampler), 0));
    highp vec2 p = q * size - 0.5;
    vec2 f = fract(p);
    highp vec2 a = (floor(p) + 0.5) / size, b = a + 1.0 / size;
    float z = mix(mix(bedDepth16(a), bedDepth16(vec2(b.x, a.y)), f.x), mix(bedDepth16(vec2(a.x, b.y)), bedDepth16(b), f.x), f.y);
    return z > 0.9999 ? vWorldPos.y + 1.0 : mix(material.params8.w, material.params9.w, z);
}
#endif

// Event bake: moi trang co 3x2 o theo profile.group, UV lightmap cua instance da ap ST.
highp vec2 eventUv(float group, highp vec2 edge) {
    vec2 tile = vec2(mod(group, 3.0), floor(group / 3.0));
    return (tile + clamp(vUv1, edge, 1.0 - edge)) / vec2(3.0, 2.0);
}

void main() {
    vec2 uv0 = vUv;
    if (material.params3.y > 0.5) uv0.x += frame.params.x * 0.00082; // skybox: cuon panorama cham theo thoi gian
    mediump vec4 tex = material.params.z > 0.5 ? vec4(1.0) : texture(sampler2D(uBaseColor, uSampler), uv0);
#ifndef TE_OPAQUE
    if (material.params.w > 1.5 && material.params5.z > 0.5) {
        // Nuoc do sau mau (FX/Water_WithColorDepth cua game goc; lacduong map-render.js COLOR_DEPTH + HAS_BED): 2 normal map
        // song cuon theo thoi gian, do sau = mat nuoc - day (bed), mau tron theo mat do, phan xa cubemap/haze theo
        // fresnel, spec mat troi, bot bo nong; alpha = .26 + .58*mat do + .12*fresnel, loai pixel ngoai bo.
        highp vec2 p = vWorldPos.xz;
        highp vec2 source = vec2(-p.x, p.y); // the gioi demo lat X so voi Unity; anh xuat lat hang
        float clock = frame.params.x;
        highp vec2 uvA = source * material.tiling.xy + fract(material.tiling.zw * clock);
        highp vec2 uvB = source * material.params4.xy + fract(material.params4.zw * clock);
        mediump vec3 wa = texture(sampler2D(uLayer0, uSampler), vec2(uvA.x, 1.0 - uvA.y)).xyz * 2.0 - 1.0;
        mediump vec3 wb = texture(sampler2D(uLayer1, uSampler), vec2(uvB.x, 1.0 - uvB.y)).xyz * 2.0 - 1.0;
        mediump vec2 slope = (wa.xy * material.params6.x + wb.xy * material.params6.y) * vec2(-1.0, 1.0) / max(0.45, wa.z + wb.z);
        float depth = 2.0;
        mediump float coverage = 1.0;
        if (material.params5.w > 0.5) {
            highp vec2 q = (p - material.params9.xy) / material.params9.z;
            vec2 rim = min(q, 1.0 - q);
            coverage = smoothstep(0.001, 0.045, min(rim.x, rim.y));
            if (coverage <= 0.0) discard;
            depth = vWorldPos.y - bedBottom(q) + slope.x * 0.055;
        }
        mediump float edge = smoothstep(-0.015, 0.22, depth) * coverage;
        if (edge < 0.005) discard;
        mediump vec3 normal = normalize(vec3(slope.x, 1.0, slope.y));
        mediump vec3 eye = normalize(vWorldPos - frame.cameraPos.xyz);
        mediump float facing = clamp(dot(-eye, normal), 0.0, 1.0);
        mediump float f = pow(1.0 - facing, 3.0);
        mediump float density = 1.0 - exp(-max(depth, 0.0) * 1.65 / max(0.45, abs(eye.y)));
        mediump vec3 env = frame.env0.x > 0.5 ? frame.envHaze.rgb : frame.skyColor.rgb * frame.skyColor.w;
        if (material.params5.z > 1.5) {
            vec2 tilt = slope * material.params6.z;
            vec3 ray = reflect(eye, normalize(vec3(tilt.x, 1.0, tilt.y)));
            env = waterReflection(vec3(-ray.x, ray.yz));
        }
        mediump float fresnel = material.params7.z > 0.0 ? pow(1.0 - facing, material.params7.z) : 1.0;
        float path = depth / max(0.18, abs(eye.y));
        mediump float tint = clamp(path / material.params7.y, 0.0, 1.0);
        float dist = length(vWorldPos - frame.cameraPos.xyz);
        float farFade = 1.0 - clamp((dist - 100.0) / 80.0, 0.0, 1.0);
        mediump float reflection = clamp(path / max(0.01, material.params7.x * farFade), 0.0, 1.0);
        mediump vec3 c = mix(vec3(0.087, 0.26, 0.19), material.baseColor.rgb, mix(density, tint, 0.55));
        mediump vec3 bounce = mix(c * material.params8.rgb, env / (1.0 + 1.35 * env), fresnel);
        mediump vec3 ambient = frame.env0.x > 0.5 ? frame.envAmbient.rgb : ambientOf(vec3(0.0, 1.0, 0.0));
        mediump vec3 sunlight = frame.env0.x > 0.5 ? frame.envSun.rgb : vec3(frame.lightDir.w);
        c = mix(c, bounce, (0.18 + 0.45 * f) * (0.75 + 0.25 * reflection)) * (ambient + sunlight * 0.65);
        float spec = pow(max(0.0, dot(reflect(eye, normal), normalize(frame.lightDir.xyz))), material.params7.w);
        c += sunlight * spec * 0.9 * sunVisibility();
        c += vec3(0.1, 0.13, 0.12) * (1.0 - smoothstep(0.04, 0.31, depth)) * (0.5 + wa.x * 0.25);
        mediump float opacity = 0.26 + 0.58 * density + 0.12 * f;
        if (frame.params.y > 0.5) {
            outColor = vec4(normal * 0.5 + 0.5, 1.0);
            return;
        }
        c = fogMix(c);
        if (frame.fogColor.w > 0.0) c = tonemapAces(c * frame.fogColor.w);
        outColor = vec4(linearToSrgb(c), edge * opacity);
        return;
    }
    if (material.params.w > 1.5) { // nuoc don gian (template water): blend, khong ghi depth
        highp vec2 p = vWorldPos.xz * material.tiling.x;
        float t = frame.params.x * material.tiling.y;
        const float e = 0.08;
        float h0 = waveHeight(p, t);
        float dhx = waveHeight(p + vec2(e, 0.0), t) - h0;
        float dhz = waveHeight(p + vec2(0.0, e), t) - h0;
        // do doc = (dh * bien do m) / (e / chu ky) -> tiling.z = bien do song (m); mac dinh 0,6
        mediump float amp = material.tiling.z * material.tiling.x;
        mediump vec3 n = normalize(vec3(-dhx * amp, e, -dhz * amp));
        mediump vec3 v = normalize(frame.cameraPos.xyz - vWorldPos);
        mediump vec3 l = normalize(frame.lightDir.xyz);
        mediump float ndv = max(dot(n, v), 0.0);
        mediump float fres = 0.04 + 0.96 * pow(1.0 - ndv, 5.0);                    // Schlick
        mediump float vis = sunVisibility();
        mediump float spec = pow(max(dot(n, normalize(l + v)), 0.0), 160.0) * (frame.env0.x > 0.5 ? 1.0 : frame.lightDir.w) * vis;
        // mau than nuoc: chu yeu anh sang moi truong (khuech tan trong nuoc), mat troi gop it -> khong bac mau
        mediump vec3 sunW = frame.env0.x > 0.5 ? frame.envSun.rgb : vec3(frame.lightDir.w);
        mediump vec3 deep = tex.rgb * material.baseColor.rgb *
                            (ambientOf(vec3(0.0, 1.0, 0.0)) + sunW * 0.25 * max(dot(n, l), 0.0) * vis);
        mediump vec3 skyRefl = frame.env0.x > 0.5 ? frame.envHaze.rgb : frame.skyColor.rgb * frame.skyColor.w; // mau troi phan chieu
        mediump vec3 color = mix(deep, skyRefl, fres) + spec * 0.6 + 0.04 * h0;   // h0: lap lanh theo song
        mediump float alpha = clamp(material.baseColor.a * tex.a + fres * (1.0 - material.baseColor.a) + spec * 0.5, 0.0, 1.0);
        color = fogMix(color);
        if (frame.params.y > 0.5) { // debug view: nhu vat unlit mau nuoc
            outColor = vec4(n * 0.5 + 0.5, 1.0);
            return;
        }
        if (frame.fogColor.w > 0.0) color = tonemapAces(color * frame.fogColor.w);
        outColor = vec4(linearToSrgb(color), alpha);
        return;
    }
#endif
    if (material.params.w > 0.5) { // terrain splat: tex = control map (trong so 4 lop)
        mediump vec4 w = tex;
        if (frame.quality.y > 0.0) {
            // Terrain xa (tier Low/Mid): chuyen dan sang chi lop trong so lon nhat trong 30 m -> ngoai do 1 tap/pixel
            // (nhanh TE_LAYER bo qua lop ~0). Khong can basemap bake; mau lech it vi lop phu da chiem da so.
            mediump float far = clamp((length(vWorldPos.xz - frame.cameraPos.xz) - frame.quality.y) * (1.0 / 30.0), 0.0, 1.0);
            mediump float m = max(max(w.r, w.g), max(w.b, w.a));
            w = mix(w, w * vec4(greaterThanEqual(w, vec4(m))), far);
        }
        mediump float sum = max(w.r + w.g + w.b + w.a, 1e-4);
        // Noise chong lap chi khi bat (frameMisc.y); lop co trong so ~0 bo qua tap (da so pixel terrain chi 1-2 lop:
        // GPU mobile gioi han boi so texel doc -> tiet kiem ~1/2 so tap).
        float n = frame.frameMisc.y > 0.5 ? valueNoise(vWorldPos.xz * (1.0 / 6.0)) : 0.0;
        mediump vec3 c = vec3(0.0);
        if (w.r > 0.004) c += TE_LAYER(uLayer0, vUv * material.tiling.x, n) * w.r;
        if (w.g > 0.004) c += TE_LAYER(uLayer1, vUv * material.tiling.y, n) * w.g;
        if (w.b > 0.004) c += TE_LAYER(uLayer2, vUv * material.tiling.z, n) * w.b;
        if (w.a > 0.004) c += TE_LAYER(uLayer3, vUv * material.tiling.w, n) * w.a;
        if (frame.frameMisc.y > 0.5) {
            c *= 0.88 + 0.24 * valueNoise(vWorldPos.xz * (1.0 / 23.0)); // bien thien macro +-12%: pha mang mau deu
        }
        tex = vec4(c / sum, 1.0);
    }
    mediump vec4 albedo = tex * material.baseColor;
#ifdef TE_OPAQUE
    // Bien the khong discard (material cutoff = 0): GPU tile-based (Adreno LRZ, Mali FPK) giu early-Z/ghi LRZ ->
    // pixel bi che khong shade. scene.frag (co discard) chi cho material alpha test / blend.
    albedo.a = 1.0;
#else
    if (material.params.x > 0.0) {
        if (frame.frameMisc.x > 0.5) {
            // MSAA alpha-to-coverage: lam sac alpha quanh cutoff theo do rong 1 pixel (fwidth) -> bien la/toc mem,
            // khong rang cua, khong bi mo khi thu nho mip. alpha ra ngoai = coverage.
            albedo.a = clamp((albedo.a - material.params.x) / max(fwidth(albedo.a), 1e-4) + 0.5, 0.0, 1.0);
            if (albedo.a <= 0.0) {
                discard;
            }
        } else if (albedo.a < material.params.x) {
            discard;
        }
    }
#endif
    mediump vec3 color;
    if (material.params.y > 0.5) {
        color = albedo.rgb;
        if (material.params3.x > 0.5) {
            // Lop nen troi (map-backdrop.js): texture (data, gia tri gamma) * tint khi hau * mau dinh, nhan trong gamma
            // roi giai ma 1 lan; khong suong (tu no la chan troi)
            // setMountains thay tint goc bang mau khi hau, khong nhan ca hai.
            mediump vec4 tint = frame.env0.x > 0.5 ? frame.envTint : material.baseColor;
            mediump vec3 g = tex.rgb * tint.rgb * vColor.rgb;
            color = srgbToLinear(clamp(g, 0.0, 1.0));
            albedo.a = tex.a * tint.a * vColor.a;
        } else if (material.params3.y > 0.5) {
            // Panorama troi (atmosphere.js makeSky): tron haze o chan troi
            mediump vec3 dir = normalize(vWorldPos - frame.cameraPos.xyz);
            color = mix(frame.envHaze.rgb, color, smoothstep(-0.045, 0.12, dir.y) * 0.94);
        }
    } else if (frame.env0.x > 0.5) {
        // Che do env (ZoneEnv; lacduong map-render.js solid): bake lightmap Unity + anh sang phang theo profile gio.
        // Khong lat normal mat sau (demo DoubleSide dung normal goc).
        mediump vec3 n = normalize(vNormal);
        albedo.rgb = mix(albedo.rgb, vec3(0.71, 0.8, 0.92), frame.envHaze.w * 0.35 * smoothstep(0.42, 0.96, abs(n.y)));
        mediump float ndl = dot(n, normalize(frame.lightDir.xyz));
        mediump float incidence = material.params3.z > 0.5 ? abs(ndl) : max(ndl, 0.0);
        mediump vec3 bake = vec3(1.0);
        mediump vec3 lit = vec3(1.0); // lightmap tho (cho specular), da tron trang dem
        mediump vec3 ambient;
        mediump float vis;
        if (material.params2.x > 0.5) {
            float mask = 0.0;
            if (material.params2.x > 1.5) {
                vec2 edge = vec2(1.5, 1.0) / vec2(textureSize(sampler2D(uLightmap, uSampler), 0));
                vec2 uv = eventUv(frame.quality.z, edge);
                lit = textureLod(sampler2D(uLightmap, uSampler), uv, 0.0).rgb;
                if (material.params2.y > 0.5) mask = textureLod(sampler2D(uMask, uSampler), uv, 0.0).r;
                if (frame.envAmbient.w > 0.0) {
                    uv = eventUv(frame.quality.w, edge);
                    lit = mix(lit, textureLod(sampler2D(uLightmap, uSampler), uv, 0.0).rgb, frame.envAmbient.w);
                    if (material.params2.y > 0.5)
                        mask = mix(mask, textureLod(sampler2D(uMask, uSampler), uv, 0.0).r, frame.envAmbient.w);
                }
            } else {
                lit = texture(sampler2D(uLightmap, uSampler), vUv1).rgb;
                if (material.params2.y > 0.5) mask = texture(sampler2D(uMask, uSampler), vUv1).r;
            }
            bake = 0.60 + lit * 0.86 + 0.115 * mask;
            if (frame.env0.y > 0.0 && material.params5.x > 0.5) {
                // Bake thu hai (SECOND_BAKE: trang lightmap dem cua Unity): other = .36 + lit*1.55 (+ .115*mask), tron theo night
                mediump vec3 litNight = texture(sampler2D(uNightLit, uSampler), vUv1).rgb;
                mediump vec3 other = 0.36 + litNight * 1.55;
                if (material.params5.y > 0.5) other += 0.115 * texture(sampler2D(uNightMask, uSampler), vUv1).r;
                bake = mix(bake, other, frame.env0.y);
                lit = mix(lit, litNight, frame.env0.y);
            }
            ambient = frame.envAmbient.rgb;          // lightmap da co AO -> khong dieu bien probe
            vis = dynamicShadow(vShadow0, vShadow1); // bong tinh da nam trong lightmap; chi nhan bong dong (NPC)
            vis = 1.0 - frame.shadowMisc.x * (1.0 - vis);
        } else {
            ambient = ambientOf(n);
            vis = sunVisibility();
        }
        if (material.params3.w > 0.5 && material.params2.x > 0.5) {
            // Pass LightMapSpecular cua game goc (gach lat san; map-render.js LIGHTMAP_SPECULAR): tinh trong gamma,
            // lightmap nhan doi, lobe nua vector theo den chinh (key), mask bang alpha texture; suong tron trong gamma.
            mediump vec3 irr = lit * 2.0;
            mediump vec3 eye = normalize(frame.cameraPos.xyz - vWorldPos);
            mediump vec3 key = material.tiling.xyz;
            mediump vec3 base = linearToSrgb(albedo.rgb);
            mediump vec3 diffuse = base * (irr + max(0.0, dot(n, key)));
            mediump float spec = pow(max(0.0, dot(normalize(eye + key), n)), material.tiling.w);
            mediump vec3 g = diffuse + spec * albedo.a * material.params4.rgb * irr;
            if (frame.env0.y > 0.0 && material.params2.z > 0.5) {
                g += linearToSrgb(texture(sampler2D(uGlow, uSampler), vUv).rgb * frame.env0.y * vec3(2.0, 0.83, 0.24));
            }
            float dist = length(vWorldPos - frame.cameraPos.xyz);
            if (frame.frameMisc.z > 0.0) g = mix(linearToSrgb(frame.envHaze.rgb), clamp(g, 0.0, 1.0), envVisibility(dist));
            color = srgbToLinear(clamp(g, 0.0, 1.0));
        } else {
            color = albedo.rgb * bake * (ambient + frame.envSun.rgb * (0.28 + 0.72 * incidence) * vis);
            if (frame.env0.y > 0.0 && material.params2.z > 0.5) {
                color += texture(sampler2D(uGlow, uSampler), vUv).rgb * frame.env0.y * vec3(2.0, 0.83, 0.24);
            }
            color = fogMix(color);
        }
    } else {
        mediump vec3 n = normalize(vNormal);
        if (!gl_FrontFacing) {
            n = -n;
        }
        mediump float ndl = dot(n, normalize(frame.lightDir.xyz));
        mediump float wrap = clamp(ndl * 0.5 + 0.5, 0.0, 1.0); // half-lambert (NPR-ish)
        wrap *= wrap;
        color = albedo.rgb * (ambientOf(n) + frame.lightDir.w * wrap * sunVisibility());
        // Suong theo khoang cach (exp), chi vat co anh sang (unlit = troi/emissive giu nguyen)
        color = fogMix(color);
    }
    if (frame.params.y > 0.5) {
        int view = int(frame.params.y + 0.5);
        vec3 n = normalize(vNormal);
        if (view == 1) {
            color = n * 0.5 + 0.5;
        } else if (view == 2) {
            color = albedo.rgb;
        } else if (view == 3) {
            color = vec3(fract(vUv), 0.0);
        } else if (view == 4) {
            float ndl = clamp(dot(n, normalize(frame.lightDir.xyz)) * 0.5 + 0.5, 0.0, 1.0);
            color = ambientOf(n) + frame.lightDir.w * ndl * ndl * sunVisibility();
        } else if (view == 7) {
            color = vec3(sunVisibility()); // bong: trang = sang
        } else if (view == 8) {
            color = vProbe1.w > 0.5 ? ambientOf(n) / max(frame.skyColor.w, 1e-3) : vec3(1.0, 0.0, 1.0); // probe (tim = khong co)
        } else {
            float shade = 0.55 + 0.45 * clamp(dot(n, normalize(frame.lightDir.xyz)), 0.0, 1.0); // giu hinh khoi
            if (view == 5) {
                int lod = int(vDebug.x + 0.5);
                color = lod == 0 ? vec3(0.2, 0.9, 0.2) : lod == 1 ? vec3(0.9, 0.9, 0.2) : lod == 2 ? vec3(0.9, 0.5, 0.1) : vec3(0.9, 0.2, 0.2);
            } else {
                color = vDebug.y > 0.5 ? vec3(0.9, 0.2, 0.9) : vec3(0.3, 0.6, 0.9);
            }
            color *= shade;
        }
        outColor = vec4(color, albedo.a);
        return;
    }
    if (frame.fogColor.w > 0.0) {
        color = tonemapAces(color * frame.fogColor.w);
    }
    outColor = vec4(linearToSrgb(color), albedo.a);
}
