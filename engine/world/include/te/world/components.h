#pragma once
// Component cot loi cua world/ (docs/02 §4.6). POD nho, khong con tro so huu; he thong (transform.h, camera.h,
// WorldSystem) thao tac qua Registry.
#include <te/core/math/all.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/asset_format.h>
#include <te/world/entity.h>

#include <cstring>

namespace te::world {

struct Name {
    static constexpr usize kMax = 32;
    char value[kMax] = {};
    void set(const char* s) noexcept {
        if (!s) {
            value[0] = '\0';
            return;
        }
        std::strncpy(value, s, kMax - 1);
        value[kMax - 1] = '\0';
    }
    const char* c_str() const noexcept { return value; }
};

// TRS cuc bo so voi cha (khong cha = the gioi). Doi xong goi markTransformDirty / setLocal.
struct LocalTransform {
    float3 position{0.0f, 0.0f, 0.0f};
    quat rotation = quat::identity();
    float3 scale{1.0f, 1.0f, 1.0f};
    float3x4 matrix() const noexcept { return float3x4::trs(position, rotation, scale); }
};

// Cache world matrix (updateTransforms ghi). Camera/renderer doc tu day.
struct WorldTransform {
    float3x4 matrix = float3x4::identity();
    float3 position() const noexcept { return matrix.translation(); }
    float3 forward() const noexcept { return normalize(matrix.column(2) * -1.0f); } // -Z cuc bo (glTF)
    float3 right() const noexcept { return normalize(matrix.column(0)); }
    float3 up() const noexcept { return normalize(matrix.column(1)); }
};

// Cay cha-con (danh sach lien ket, khong cap phat). depth = so to tien (0 = goc).
struct Hierarchy {
    Entity parent = kNullEntity;
    Entity firstChild = kNullEntity;
    Entity nextSibling = kNullEntity;
    Entity prevSibling = kNullEntity;
    u32 depth = 0;
    u32 childCount = 0;
};

// Tag: LocalTransform doi, can tinh lai WorldTransform (ca cay con).
struct TransformDirty {};

// Scene da cook (prefab/NPC/zone) gan vao entity: WorldSystem dong bo root cua scene theo WorldTransform.
struct SceneInstance {
    renderer::SceneHandle handle;
    resource::AssetId scene = resource::kInvalidAssetId;
    float3x4 synced = float3x4::identity(); // root da gui renderer lan cuoi
    bool ownsScene = true;                  // true: destroyEntity goi removeScene
};

// Camera phoi canh (nhin theo -Z cuc bo, reverse-Z vo cuc). primary: camera dung de render.
struct CameraComponent {
    f32 fovYRad = 0.9599f; // 55 do
    f32 nearZ = 0.5f;
    bool primary = true;
};

// NPC tu bang spawn (NpcSpawner): thong tin bang game.
struct NpcInfo {
    u32 uid = 0;
    resource::AssetId clip = resource::kInvalidAssetId;
};

} // namespace te::world
