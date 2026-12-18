#include "cook_light.h"

#include "cook_bvh.h"

#include <te/core/log.h>
#include <te/core/math/mat.h>
#include <te/core/time.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

namespace te::cook {

namespace {

struct TriAttr { // song song voi tri trong BVH
    i32 material = -1;
    i32 image = -1; // alpha test: anh base color (alpha) ; -1 = khong can test
    float2 uv[3];
};

struct Occluders {
    std::vector<Tri> tris;
    std::vector<TriAttr> attrs;
};

bool castsShadow(const ImportedPrimitive& p, const std::vector<MaterialClass>& classes) {
    if (!p.joints.empty() || p.material < 0 || static_cast<usize>(p.material) >= classes.size()) return false;
    const MaterialClass& c = classes[static_cast<usize>(p.material)];
    if (c.sky) return false;
    return c.tmpl == resource::MaterialTemplate::Opaque || c.tmpl == resource::MaterialTemplate::AlphaTest ||
           c.tmpl == resource::MaterialTemplate::Unlit;
}

void collect(const ImportedScene& scene, const std::vector<MaterialClass>& classes, const std::vector<DecodedImage>& images,
             Occluders& out) {
    std::vector<float3x4> world(scene.nodes.size());
    for (usize ni = 0; ni < scene.nodes.size(); ++ni) {
        const ImportedNode& n = scene.nodes[ni];
        world[ni] = n.parent < 0 ? n.local : world[static_cast<usize>(n.parent)] * n.local;
        if (n.mesh < 0 || static_cast<usize>(n.mesh) >= scene.meshes.size() || n.skin >= 0) continue;
        for (const ImportedPrimitive& p : scene.meshes[static_cast<usize>(n.mesh)].primitives) {
            if (!castsShadow(p, classes)) continue;
            const ImportedMaterial& m = scene.materials[static_cast<usize>(p.material)];
            const bool alphaTest = classes[static_cast<usize>(p.material)].tmpl == resource::MaterialTemplate::AlphaTest;
            i32 image = -1;
            if (alphaTest && m.baseColorImage >= 0 && static_cast<usize>(m.baseColorImage) < images.size() &&
                images[static_cast<usize>(m.baseColorImage)].width && p.uv0.size() == p.positions.size()) {
                image = m.baseColorImage;
            }
            for (usize i = 0; i + 2 < p.indices.size(); i += 3) {
                const u32 i0 = p.indices[i], i1 = p.indices[i + 1], i2 = p.indices[i + 2];
                if (i0 >= p.positions.size() || i1 >= p.positions.size() || i2 >= p.positions.size()) continue;
                Tri t;
                t.a = transformPoint(world[ni], p.positions[i0]);
                t.b = transformPoint(world[ni], p.positions[i1]);
                t.c = transformPoint(world[ni], p.positions[i2]);
                TriAttr a;
                a.material = p.material;
                a.image = image;
                if (image >= 0) {
                    a.uv[0] = p.uv0[i0];
                    a.uv[1] = p.uv0[i1];
                    a.uv[2] = p.uv0[i2];
                }
                out.tris.push_back(t);
                out.attrs.push_back(a);
            }
        }
    }
}

// Alpha tai diem cham (nearest, repeat) >= cutoff?
bool alphaPass(const DecodedImage& img, const TriAttr& a, f32 u, f32 v, f32 cutoff) {
    const float2 uv = a.uv[0] * (1.0f - u - v) + a.uv[1] * u + a.uv[2] * v;
    f32 fx = uv.x - std::floor(uv.x), fy = uv.y - std::floor(uv.y);
    const u32 x = std::min(img.width - 1, static_cast<u32>(fx * static_cast<f32>(img.width)));
    const u32 y = std::min(img.height - 1, static_cast<u32>(fy * static_cast<f32>(img.height)));
    const u8 alpha = img.rgba[(static_cast<usize>(y) * img.width + x) * 4 + 3];
    return static_cast<f32>(alpha) / 255.0f >= cutoff;
}

// Albedo trung binh moi material (baseColor x trung binh texture) de tinh bounce.
std::vector<float3> averageAlbedo(const ImportedScene& scene, const std::vector<DecodedImage>& images) {
    std::vector<float3> out(scene.materials.size(), float3(0.5f, 0.5f, 0.5f));
    for (usize mi = 0; mi < scene.materials.size(); ++mi) {
        const ImportedMaterial& m = scene.materials[mi];
        float3 c(m.baseColor.x, m.baseColor.y, m.baseColor.z);
        if (!m.splat && m.baseColorImage >= 0 && static_cast<usize>(m.baseColorImage) < images.size()) {
            const DecodedImage& img = images[static_cast<usize>(m.baseColorImage)];
            if (img.width && img.height) {
                f64 r = 0, g = 0, b = 0;
                u64 n = 0;
                const u32 step = std::max(1u, std::max(img.width, img.height) / 64);
                for (u32 y = 0; y < img.height; y += step) {
                    for (u32 x = 0; x < img.width; x += step) {
                        const u8* p = &img.rgba[(static_cast<usize>(y) * img.width + x) * 4];
                        r += p[0];
                        g += p[1];
                        b += p[2];
                        ++n;
                    }
                }
                if (n) {
                    // sRGB -> tuyen tinh gan dung (^2.2)
                    const f32 inv = 1.0f / (255.0f * static_cast<f32>(n));
                    c.x *= std::pow(static_cast<f32>(r) * inv, 2.2f);
                    c.y *= std::pow(static_cast<f32>(g) * inv, 2.2f);
                    c.z *= std::pow(static_cast<f32>(b) * inv, 2.2f);
                }
            }
        }
        out[mi] = c;
    }
    return out;
}

} // namespace

bool cookZoneLight(const ImportedScene& scene, const std::vector<MaterialClass>& classes,
                   const std::vector<DecodedImage>& images, const LightBakeOptions& opt, resource::PakSetWriter& pak,
                   LightBakeStats& stats, resource::AssetId& outId) {
    outId = resource::kInvalidAssetId;
    if (!opt.enabled) return true;
    Occluders occ;
    collect(scene, classes, images, occ);
    if (occ.tris.empty()) {
        TE_LOG_INFO("cooker", "  light: bo qua (khong co tam giac tinh)");
        return true;
    }
    const std::vector<TriAttr> attrs = std::move(occ.attrs);
    TriBvh bvh;
    bvh.build(std::move(occ.tris));
    const AABB bounds = bvh.bounds();
    if (bounds.size().x < 20.0f && bounds.size().z < 20.0f) {
        TE_LOG_INFO("cooker", "  light: bo qua (scene nho %.0fx%.0f m: prefab, dung probe cua zone)", static_cast<f64>(bounds.size().x),
                    static_cast<f64>(bounds.size().z));
        return true;
    }
    auto accept = [&](u32 ti, f32 u, f32 v) {
        const TriAttr& a = attrs[ti];
        if (a.image < 0) return true;
        return alphaPass(images[static_cast<usize>(a.image)], a, u, v, scene.materials[static_cast<usize>(a.material)].alphaCutoff);
    };

    // --- ban do bong tinh ---
    Stopwatch sw;
    const float3 L = normalize(opt.sunDir);
    const float3 center = bounds.center();
    const f32 radius = length(bounds.extents()) + 1.0f;
    const float3 up = std::fabs(L.y) > 0.99f ? float3(0.0f, 0.0f, 1.0f) : float3(0.0f, 1.0f, 0.0f);
    const float4x4 view = float4x4::lookAt(center + L * radius, center, up);
    // hop view-space cua bounds
    f32 l = 3.0e38f, r = -3.0e38f, b = 3.0e38f, t = -3.0e38f, zMin = 3.0e38f, zMax = -3.0e38f;
    for (int k = 0; k < 8; ++k) {
        const float3 corner((k & 1) ? bounds.max.x : bounds.min.x, (k & 2) ? bounds.max.y : bounds.min.y,
                            (k & 4) ? bounds.max.z : bounds.min.z);
        const float3 vp = transformPoint(view, corner);
        l = std::min(l, vp.x);
        r = std::max(r, vp.x);
        b = std::min(b, vp.y);
        t = std::max(t, vp.y);
        zMin = std::min(zMin, vp.z);
        zMax = std::max(zMax, vp.z);
    }
    const f32 zNear = -zMax - 0.5f, zFar = -zMin + 0.5f; // view nhin theo -z
    f32 texel = opt.texelSize > 0.01f ? opt.texelSize : 0.5f;
    u32 w = static_cast<u32>(std::ceil((r - l) / texel)), h = static_cast<u32>(std::ceil((t - b) / texel));
    while ((w > opt.maxShadowSize || h > opt.maxShadowSize) && texel < 64.0f) {
        texel *= 2.0f;
        w = static_cast<u32>(std::ceil((r - l) / texel));
        h = static_cast<u32>(std::ceil((t - b) / texel));
    }
    w = std::max(w, 1u);
    h = std::max(h, 1u);
    // mo rong hop cho chan texel
    const f32 cx = (l + r) * 0.5f, cy = (b + t) * 0.5f;
    l = cx - static_cast<f32>(w) * texel * 0.5f;
    r = cx + static_cast<f32>(w) * texel * 0.5f;
    b = cy - static_cast<f32>(h) * texel * 0.5f;
    t = cy + static_cast<f32>(h) * texel * 0.5f;
    const float4x4 proj = float4x4::orthographic(l, r, b, t, zNear, zFar);
    const float4x4 sunViewProj = proj * view;
    const float4x4 invView = inverse(view);
    const float3 right = transformVector(invView, float3(1.0f, 0.0f, 0.0f));
    const float3 upV = transformVector(invView, float3(0.0f, 1.0f, 0.0f));
    const float3 eye = center + L * radius;
    const float3 dir = -L; // tu mat troi vao scene
    std::vector<u8> shadow(static_cast<usize>(w) * h * 2u, 255);
    std::atomic<u32> nextRow{0};
    std::atomic<u32> lit{0};
    const f32 depthRange = zFar - zNear;
    auto shadowWork = [&]() {
        u32 localLit = 0;
        for (;;) {
            const u32 y = nextRow.fetch_add(1);
            if (y >= h) break;
            for (u32 x = 0; x < w; ++x) {
                // hang 0 = tren (ndc y = +1)
                const f32 vx = l + (static_cast<f32>(x) + 0.5f) * texel;
                const f32 vy = t - (static_cast<f32>(y) + 0.5f) * texel;
                const float3 o = eye + right * vx + upV * vy + dir * zNear;
                RayHit hit;
                u32 d16 = 65535;
                if (bvh.raycast(o, dir, 0.0f, depthRange, hit, accept)) {
                    const f32 dn = hit.t / depthRange;
                    d16 = static_cast<u32>(std::min(dn, 1.0f) * 65534.0f + 0.5f);
                } else {
                    ++localLit;
                }
                u8* px = &shadow[(static_cast<usize>(y) * w + x) * 2u];
                px[0] = static_cast<u8>(d16 >> 8);
                px[1] = static_cast<u8>(d16 & 255u);
            }
        }
        lit.fetch_add(localLit);
    };
    parallelRun(opt.threads, h, shadowWork);
    const f64 shadowMs = sw.elapsedMs();
    sw.reset();

    // --- probe ---
    const f32 spacing = opt.probeSpacing > 0.5f ? opt.probeSpacing : 8.0f;
    const float3 size = bounds.size();
    const u32 gx = std::max(1u, static_cast<u32>(std::ceil(size.x / spacing)));
    const u32 gz = std::max(1u, static_cast<u32>(std::ceil(size.z / spacing)));
    const float3 origin(bounds.min.x + (size.x - static_cast<f32>(gx - 1) * spacing) * 0.5f, bounds.min.y,
                        bounds.min.z + (size.z - static_cast<f32>(gz - 1) * spacing) * 0.5f);
    std::vector<resource::LightProbe> probes(static_cast<usize>(gx) * gz);
    const std::vector<float3> albedo = averageAlbedo(scene, images);
    const u32 nRays = std::max(8u, opt.probeRays);
    std::vector<float3> dirs(nRays);
    {
        const f32 golden = 2.39996323f; // pi (3 - sqrt 5)
        for (u32 i = 0; i < nRays; ++i) {
            const f32 y = 1.0f - (static_cast<f32>(i) + 0.5f) * 2.0f / static_cast<f32>(nRays);
            const f32 rad = std::sqrt(std::max(0.0f, 1.0f - y * y));
            const f32 phi = golden * static_cast<f32>(i);
            dirs[i] = float3(std::cos(phi) * rad, y, std::sin(phi) * rad);
        }
    }
    std::atomic<u32> nextProbe{0};
    std::atomic<u32> valid{0};
    const f32 weight = 4.0f * 3.14159265f / static_cast<f32>(nRays);
    auto probeWork = [&]() {
        u32 localValid = 0;
        for (;;) {
            const u32 k = nextProbe.fetch_add(1);
            if (k >= probes.size()) break;
            resource::LightProbe& lp = probes[k];
            const u32 ix = k % gx, iz = k / gx;
            const float3 top(origin.x + static_cast<f32>(ix) * spacing, bounds.max.y + 1.0f,
                             origin.z + static_cast<f32>(iz) * spacing);
            RayHit ground;
            lp.position = top;
            lp.skyVisibility = -1.0f;
            for (int i = 0; i < 12; ++i) lp.sh[i] = 0.0f;
            // tim mat dat: mat nam ngang THAP NHAT theo tia tu tren xuong (duoi mai/trong nha, noi nguoi choi di; mai
            // nha / cau chi la lop tren) -> duyet het cac diem cham
            f32 tMin = 0.0f;
            f32 groundT = -1.0f;
            for (int tries = 0; tries < 64; ++tries) {
                if (!bvh.raycast(top, float3(0.0f, -1.0f, 0.0f), tMin, size.y + 2.0f, ground, accept)) break;
                const Tri& tri = bvh.triangle(ground.tri);
                const float3 n = cross(tri.b - tri.a, tri.c - tri.a);
                if (std::fabs(n.y) > 0.3f * length(n)) {
                    groundT = ground.t;
                }
                tMin = ground.t + 1e-3f;
            }
            if (groundT < 0.0f) continue;
            lp.position = top + float3(0.0f, -groundT + opt.probeHeight, 0.0f);
            u32 upRays = 0, upOpen = 0;
            for (u32 i = 0; i < nRays; ++i) {
                const float3& d = dirs[i];
                float3 radiance;
                RayHit hit;
                if (bvh.raycast(lp.position, d, 1e-3f, 200.0f, hit, accept)) {
                    const i32 mat = attrs[hit.tri].material;
                    const float3 a = mat >= 0 && static_cast<usize>(mat) < albedo.size() ? albedo[static_cast<usize>(mat)]
                                                                                           : float3(0.5f, 0.5f, 0.5f);
                    radiance = a * opt.bounce;
                } else {
                    radiance = d.y > 0.0f ? float3(1.0f, 1.0f, 1.0f) : float3(0.35f, 0.35f, 0.35f);
                    if (d.y > 0.0f) ++upOpen;
                }
                if (d.y > 0.0f) ++upRays;
                const f32 y00 = 0.282095f * weight, y1 = 0.488603f * weight;
                lp.sh[0] += radiance.x * y00;
                lp.sh[1] += radiance.y * y00;
                lp.sh[2] += radiance.z * y00;
                lp.sh[3] += radiance.x * y1 * d.y;
                lp.sh[4] += radiance.y * y1 * d.y;
                lp.sh[5] += radiance.z * y1 * d.y;
                lp.sh[6] += radiance.x * y1 * d.z;
                lp.sh[7] += radiance.y * y1 * d.z;
                lp.sh[8] += radiance.z * y1 * d.z;
                lp.sh[9] += radiance.x * y1 * d.x;
                lp.sh[10] += radiance.y * y1 * d.x;
                lp.sh[11] += radiance.z * y1 * d.x;
            }
            lp.skyVisibility = upRays ? static_cast<f32>(upOpen) / static_cast<f32>(upRays) : 1.0f;
            ++localValid;
        }
        valid.fetch_add(localValid);
    };
    parallelRun(opt.threads, probes.size(), probeWork);
    const f64 probeMs = sw.elapsedMs();

    // --- blob ---
    resource::LightBakeHeader hdr;
    hdr.header.type = static_cast<u16>(resource::AssetType::LightBake);
    hdr.sunDir = L;
    hdr.texelSize = texel;
    hdr.sunViewProj = sunViewProj;
    hdr.bounds = bounds;
    hdr.shadowWidth = w;
    hdr.shadowHeight = h;
    hdr.shadowOffset = alignUp(static_cast<u32>(sizeof(resource::LightBakeHeader)), 16u);
    hdr.probeCount = static_cast<u32>(probes.size());
    hdr.probesOffset = alignUp(hdr.shadowOffset + static_cast<u32>(shadow.size()), 16u);
    hdr.gridX = gx;
    hdr.gridZ = gz;
    hdr.probeSpacing = spacing;
    hdr.gridOrigin = origin;
    hdr.probeHeight = opt.probeHeight;
    hdr.depthBias = 1.5f * texel / depthRange + 1.0f / 65535.0f; // ~1,5 texel theo chieu sau (doc nghieng) + luong tu
    hdr.header.size = alignUp(hdr.probesOffset + static_cast<u32>(probes.size() * sizeof(resource::LightProbe)), 16u);
    Vector<u8> blob;
    blob.resize(hdr.header.size, 0);
    std::memcpy(blob.data(), &hdr, sizeof(hdr));
    std::memcpy(blob.data() + hdr.shadowOffset, shadow.data(), shadow.size());
    std::memcpy(blob.data() + hdr.probesOffset, probes.data(), probes.size() * sizeof(resource::LightProbe));
    const std::string path = "light/" + scene.name;
    if (!pak.add(path.c_str(), resource::AssetType::LightBake, blob.span())) {
        TE_LOG_ERROR("cooker", "light '%s' trung id", path.c_str());
        return false;
    }
    outId = resource::makeAssetId(path.c_str());
    ++stats.zones;
    stats.shadowWidth = w;
    stats.shadowHeight = h;
    stats.shadowLit = lit.load();
    stats.probes += static_cast<u32>(probes.size());
    stats.probesValid += valid.load();
    stats.triangles += static_cast<u32>(bvh.triangleCount());
    stats.bytes += blob.size();
    stats.shadowMs += shadowMs;
    stats.probeMs += probeMs;
    TE_LOG_INFO("cooker", "  light: bong %ux%u (texel %.2f m, %.0f%% sang, %.0f ms), probe %ux%u (%u co dat, %u tia, %.0f ms), "
                "%u tam giac, %.1f MB",
                w, h, static_cast<f64>(texel), 100.0 * lit.load() / (static_cast<f64>(w) * h), shadowMs, gx, gz, valid.load(),
                nRays, probeMs, static_cast<u32>(bvh.triangleCount()), static_cast<f64>(blob.size()) / 1e6);
    return true;
}

} // namespace te::cook
