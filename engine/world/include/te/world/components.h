#pragma once
// Component cot loi cua world/ (docs/02 §4.6). POD nho, khong con tro so huu; he thong (transform.h, camera.h,
// WorldSystem) thao tac qua Registry.
#include <te/audio/audio.h>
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

// Nhan vat di chuyen bang capsule tren CollisionMesh cua zone (te/physics/character_controller.h). position = chan =
// LocalTransform.position (entity goc). velocityY: roi tu do khi khong co nen.
struct CharacterBody {
    f32 radius = 0.4f;
    f32 height = 1.8f;
    f32 stepHeight = 0.5f;
    f32 maxSlopeDeg = 50.0f;
    f32 velocityY = 0.0f;
    bool grounded = false;
    bool useCollision = true; // false: chi di tren navmesh (khong co collision/<zone>)
};

// Di theo duong navmesh (click-to-move): waypoints[cursor..count) -> dich; speed m/s; quay mat theo huong di.
struct NavAgent {
    static constexpr u32 kMaxWaypoints = 32;
    float3 waypoints[kMaxWaypoints];
    u32 count = 0, cursor = 0;
    f32 speed = 4.5f;         // toc do muc tieu (m/s) khi co duong
    f32 turnRateRad = 12.0f;  // rad/s quay mat
    f32 arriveDistance = 0.1f;
    float3 velocity;          // van toc ngang frame truoc (m/s)
    bool moving() const noexcept { return cursor < count; }
};

// Doi clip theo toc do: idle / walk / run (crossfade qua SceneRenderer::playAnimation). state do updateLocomotion dat.
struct Locomotion {
    resource::AssetId idle = resource::kInvalidAssetId, walk = resource::kInvalidAssetId, run = resource::kInvalidAssetId;
    f32 walkSpeed = 1.6f; // >= -> walk; >= runSpeed -> run (hysteresis 10%)
    f32 runSpeed = 3.5f;
    f32 blendSec = 0.2f;
    bool controlled = false; // pose supplied by animation::Controller
    u8 state = 255; // 0 idle, 1 walk, 2 run; 255 = chua phat (update dau phat idle)
    f32 speed = 0.0f; // toc do ngang do duoc (m/s)
};

// Nguoi choi dieu khien (1 entity): camera theo sau, click-to-move.
struct PlayerTag {};

// Nguon am dat trong canh (AudioBank cua zone): phat khi nguoi nghe vao tam (far * 1,5), dung khi ra xa (far * 2).
struct AudioSourceComponent {
    audio::ClipHandle clip;
    audio::VoiceHandle voice; // dang phat (khong hop le = im)
    f32 nearDistance = 5.0f, farDistance = 10.0f;
    f32 volume = 1.0f, pitch = 1.0f;
    bool loop = true;
    bool autoPlay = true;
    bool played = false; // nguon 1 lan (khong loop) da phat
    u32 id = 0;
};

} // namespace te::world
