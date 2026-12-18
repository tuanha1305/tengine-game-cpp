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
    vec4 quality;         // x = bong tinh 1 tap (1; 0 = PCF 2x2 4 tap), y = terrain xa chi lop troi (m, 0 = tat), zw = du phong
} frame;
layout(set = 0, binding = 1) uniform texture2D uStaticShadow;     // RG8 hi/lo depth16 (bake); 1x1 (255,255) khi khong co
layout(set = 0, binding = 2) uniform sampler uStaticSampler;      // nearest, clamp
layout(set = 0, binding = 3) uniform texture2D uShadowAtlas;      // D32 cascade canh nhau
layout(set = 0, binding = 4) uniform samplerShadow uShadowSampler; // compare LessEqual, linear (PCF 2x2 phan cung)

layout(set = 1, binding = 0) uniform texture2D uBaseColor;
layout(set = 1, binding = 1) uniform sampler uSampler;
layout(set = 1, binding = 2) uniform MaterialData {
    vec4 baseColor;
    vec4 params; // x = alpha cutoff (0 = khong test), y = unlit (1), z = khong co texture (1), w = splat (1) / nuoc (2)
    vec4 tiling; // splat: so lan lap UV moi lop; nuoc: x = chu ky song/m, y = toc do, z = bien do (m)
} material;
layout(set = 1, binding = 3) uniform texture2D uLayer0;
layout(set = 1, binding = 4) uniform texture2D uLayer1;
layout(set = 1, binding = 5) uniform texture2D uLayer2;
layout(set = 1, binding = 6) uniform texture2D uLayer3;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec2 vUv;
layout(location = 2) in vec3 vWorldPos;
layout(location = 3) flat in vec2 vDebug; // x = lod, y = hlod proxy (1)
layout(location = 4) in vec3 vStatic;
layout(location = 5) in vec3 vShadow0;
layout(location = 6) in vec3 vShadow1;
layout(location = 7) flat in vec4 vProbe0;
layout(location = 8) flat in vec4 vProbe1;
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
    mediump vec3 hemi = mix(frame.groundColor.rgb, frame.skyColor.rgb, up);
    if (frame.shadowMisc.w > 0.5 && vProbe1.w > 0.5) {
        hemi = mix(frame.groundColor.rgb * vProbe1.rgb, frame.skyColor.rgb * vProbe0.rgb, up);
    }
    return hemi * frame.skyColor.w;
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
#endif

void main() {
    mediump vec4 tex = material.params.z > 0.5 ? vec4(1.0) : texture(sampler2D(uBaseColor, uSampler), vUv);
#ifndef TE_OPAQUE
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
        mediump float spec = pow(max(dot(n, normalize(l + v)), 0.0), 160.0) * frame.lightDir.w * vis;
        // mau than nuoc: chu yeu anh sang moi truong (khuech tan trong nuoc), mat troi gop it -> khong bac mau
        mediump vec3 deep = tex.rgb * material.baseColor.rgb *
                            (ambientOf(vec3(0.0, 1.0, 0.0)) + frame.lightDir.w * 0.25 * max(dot(n, l), 0.0) * vis);
        mediump vec3 skyRefl = frame.skyColor.rgb * frame.skyColor.w;              // mau troi (hemisphere) phan chieu
        mediump vec3 color = mix(deep, skyRefl, fres) + spec * 0.6 + 0.04 * h0;   // h0: lap lanh theo song
        mediump float alpha = clamp(material.baseColor.a * tex.a + fres * (1.0 - material.baseColor.a) + spec * 0.5, 0.0, 1.0);
        float d = max(length(vWorldPos - frame.cameraPos.xyz) - frame.frameMisc.w, 0.0);
        color = mix(color, frame.fogColor.rgb, 1.0 - exp(-d * frame.frameMisc.z));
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
        float d = max(length(vWorldPos - frame.cameraPos.xyz) - frame.frameMisc.w, 0.0);
        mediump float fog = 1.0 - exp(-d * frame.frameMisc.z);
        color = mix(color, frame.fogColor.rgb, fog);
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
