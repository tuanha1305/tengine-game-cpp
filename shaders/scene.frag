#version 450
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
    vec4 frameMisc;       // x = MSAA alpha-to-coverage (1: alpha test xuat alpha lam coverage), yzw du phong
} frame;
layout(set = 0, binding = 1) uniform texture2D uStaticShadow;     // RG8 hi/lo depth16 (bake); 1x1 (255,255) khi khong co
layout(set = 0, binding = 2) uniform sampler uStaticSampler;      // nearest, clamp
layout(set = 0, binding = 3) uniform texture2D uShadowAtlas;      // D32 cascade canh nhau
layout(set = 0, binding = 4) uniform samplerShadow uShadowSampler; // compare LessEqual, linear (PCF 2x2 phan cung)

layout(set = 1, binding = 0) uniform texture2D uBaseColor;
layout(set = 1, binding = 1) uniform sampler uSampler;
layout(set = 1, binding = 2) uniform MaterialData {
    vec4 baseColor;
    vec4 params; // x = alpha cutoff (0 = khong test), y = unlit (1), z = khong co texture (1), w = splat (1)
    vec4 tiling; // splat: so lan lap UV moi lop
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
layout(location = 0) out vec4 outColor;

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

vec3 ambientOf(vec3 n) {
    float up = n.y * 0.5 + 0.5;
    vec3 hemi = mix(frame.groundColor.rgb, frame.skyColor.rgb, up);
    if (frame.shadowMisc.w > 0.5 && vProbe1.w > 0.5) {
        hemi = mix(frame.groundColor.rgb * vProbe1.rgb, frame.skyColor.rgb * vProbe0.rgb, up);
    }
    return hemi * frame.skyColor.w;
}

float sunVisibility() {
    float s = min(staticShadow(vStatic), dynamicShadow(vShadow0, vShadow1));
    return 1.0 - frame.shadowMisc.x * (1.0 - s);
}

vec3 linearToSrgb(vec3 c) {
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

void main() {
    vec4 tex = material.params.z > 0.5 ? vec4(1.0) : texture(sampler2D(uBaseColor, uSampler), vUv);
    if (material.params.w > 0.5) { // terrain splat: tex = control map (trong so 4 lop)
        vec4 w = tex;
        float sum = max(w.r + w.g + w.b + w.a, 1e-4);
        vec3 c = texture(sampler2D(uLayer0, uSampler), vUv * material.tiling.x).rgb * w.r +
                 texture(sampler2D(uLayer1, uSampler), vUv * material.tiling.y).rgb * w.g +
                 texture(sampler2D(uLayer2, uSampler), vUv * material.tiling.z).rgb * w.b +
                 texture(sampler2D(uLayer3, uSampler), vUv * material.tiling.w).rgb * w.a;
        tex = vec4(c / sum, 1.0);
    }
    vec4 albedo = tex * material.baseColor;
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
    vec3 color;
    if (material.params.y > 0.5) {
        color = albedo.rgb;
    } else {
        vec3 n = normalize(vNormal);
        if (!gl_FrontFacing) {
            n = -n;
        }
        float ndl = dot(n, normalize(frame.lightDir.xyz));
        float wrap = clamp(ndl * 0.5 + 0.5, 0.0, 1.0); // half-lambert (NPR-ish)
        wrap *= wrap;
        color = albedo.rgb * (ambientOf(n) + frame.lightDir.w * wrap * sunVisibility());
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
    outColor = vec4(linearToSrgb(color), albedo.a);
}
