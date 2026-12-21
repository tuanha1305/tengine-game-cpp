#pragma once
// Moi truong zone (asset ZoneEnv, docs/02 §4.10): danh gia profile theo gio/thoi tiet -> SceneLighting che do env.
// Cong thuc bam theo lacduong-threejs (map-environment.js stage()/illumination(), map-render.js render(), map-backdrop.js
// fogScale) de anh ra giong game goc: mat troi quay theo gio quanh huong goc, ambient palette 4 khung gio, haze = mau
// suong cua profile, suong Unity exp2 voi he so "aerial" giu tieu diem ro khi camera tren cao, tint lop nui nen.
#include <te/core/core.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/asset_format.h>

namespace te::renderer {

enum class ZoneWeather : u8 { Clear = 0, Rain = 1, Fog = 2, Snow = 3, Sand = 4 };

struct ZoneEnvInput {
    f32 hour = 12.0f;                 // gio trong ngay (0..24, lap vong)
    ZoneWeather weather = ZoneWeather::Clear;
    u32 qualityTier = 2;              // 0 Low, 1 Mid, 2 High: mat do suong theo tier cua profile
    f32 focusDistance = 0.0f;         // khoang cach camera -> tieu diem (m); > ~10 m = camera tren cao -> suong thua dan
    f32 sceneSpan = 100.0f;           // kich thuoc canh (m): mat do suong khi thoi tiet khong co profile
    u32 eventA = 0, eventB = 0;      // slot profile, khac chi so nhom lightmap
    f32 eventBlend = 0.0f;
};

struct ZoneEnvResult {
    u32 slotA = 2, slotB = 2;         // profile dang blend (slot ZoneEnvProfile)
    f32 t = 0.0f;                     // 0 = A, 1 = B
    f32 night = 0.0f;
    bool cloud = false;
    resource::AssetId skyA = resource::kInvalidAssetId, skyB = resource::kInvalidAssetId; // panorama troi cua A/B
    resource::AssetId lutA = resource::kInvalidAssetId, lutB = resource::kInvalidAssetId;
};

// Danh gia blob ZoneEnv -> light (envMode = true, lightDir, envSun/Ambient/Haze, suong, tint, exposure = 0, clearColor).
// false = blob khong hop le / khong co profile (light giu nguyen).
TE_API bool evalZoneEnv(Span<const u8> blob, const ZoneEnvInput& in, SceneLighting& light, ZoneEnvResult* out = nullptr);

// He so aerial (map-backdrop.js fogScale): muc duong pho = 1; camera cang xa tieu diem suong cang thua.
TE_API f32 zoneFogScale(f32 distance, u32 mode, f32 density, f32 start, f32 end) noexcept;

} // namespace te::renderer
