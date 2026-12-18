#pragma once
// Bake anh sang tinh cua zone (docs/03 §4, roadmap 54) -> asset "light/<zone>" (LightBakeHeader):
//  - ban do bong mat troi tinh: chieu ortho theo huong mat troi, moi texel 1 tia tu phia mat troi qua BVH tam giac
//    opaque/alpha test tinh (alpha test: doc alpha texture tai diem cham), depth 16 bit RG8 (65535 = troi);
//  - luoi probe SH L1 RGB tren XZ: moi probe dat probeHeight tren mat dat (tia xuong), ban probeRays tia Fibonacci:
//    tia len troi khong cham -> radiance troi 1; cham -> albedo trung binh material x bounce; skyVisibility = ti le tia
//    nua cau tren khong cham.
// Chay truoc atlas/merge (tam giac goc). Scene prefab (co skin) khong bake.
#include "cook_material.h"
#include "cook_texture.h"
#include "cook_types.h"

#include <te/resource/manifest.h>

#include <vector>

namespace te::cook {

struct LightBakeOptions {
    bool enabled = true;
    float3 sunDir{0.4f, 1.0f, 0.3f}; // huong toi mat troi (world); khop SceneLighting::lightDir mac dinh
    f32 texelSize = 0.5f;            // m / texel bong
    u32 maxShadowSize = 2048;        // canh toi da (texel lon hon neu zone qua rong)
    f32 probeSpacing = 8.0f;         // m
    f32 probeHeight = 1.2f;          // probe cach mat dat (m)
    u32 probeRays = 64;              // tia moi probe
    f32 bounce = 0.35f;              // he so phan xa khi tia cham (albedo x bounce)
    u32 threads = 0;                 // 0 = so core
};

struct LightBakeStats {
    u32 zones = 0;
    u32 shadowWidth = 0, shadowHeight = 0, shadowLit = 0; // texel sang (troi) cua ban do cuoi
    u32 probes = 0, probesValid = 0, triangles = 0;
    u64 bytes = 0;
    f64 shadowMs = 0.0, probeMs = 0.0;
};

// Cook light/<zone> vao pak; outId = id asset (0 neu khong bake: khong co tam giac). false = loi pak.
bool cookZoneLight(const ImportedScene& scene, const std::vector<MaterialClass>& classes,
                   const std::vector<DecodedImage>& images, const LightBakeOptions& opt, resource::PakSetWriter& pak,
                   LightBakeStats& stats, resource::AssetId& outId);

} // namespace te::cook
