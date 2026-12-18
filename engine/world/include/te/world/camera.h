#pragma once
// Camera cua world/: entity co CameraComponent + WorldTransform -> renderer::SceneCamera (view = nhin theo -Z cuc bo,
// proj reverse-Z vo cuc). Kem bo dieu khien orbit/di bo (OrbitRig) dung cho viewer, editor va camera theo nhan vat.
#include <te/world/components.h>

namespace te::world {

// Orbit quanh target: yaw quanh +Y, pitch (+ = nhin xuong), distance. walk: mat dat tai target, nhin theo yaw/pitch.
struct OrbitRig {
    float3 target{0.0f, 0.0f, 0.0f};
    f32 yaw = 0.6f;
    f32 pitch = 0.45f;
    f32 distance = 50.0f;
    f32 minDistance = 0.5f;
    f32 maxDistance = 100000.0f;
    f32 minPitch = -1.4f, maxPitch = 1.4f;
    bool walk = false;

    TE_API void rotate(f32 dYaw, f32 dPitch) noexcept;
    // zoom > 0 lai gan (nhan 1 - 0.1 * zoom); walk: doi cao do target.
    TE_API void zoom(f32 amount) noexcept;
    // Dich target theo huong nhin (phang XZ): forward/right don vi the gioi.
    TE_API void pan(f32 forward, f32 right) noexcept;
    TE_API float3 forwardXZ() const noexcept; // huong nhin chieu xuong mat phang XZ (don vi)
    TE_API float3 eye() const noexcept;
    TE_API LocalTransform transform() const noexcept;
};

// Quaternion de -Z cuc bo nhin theo forward, +Y gan up.
TE_API quat lookRotation(float3 forward, float3 up = float3::unitY()) noexcept;
TE_API LocalTransform lookTransform(float3 eye, float3 target, float3 up = float3::unitY()) noexcept;
// SceneCamera tu transform + camera. aspect = w/h.
TE_API renderer::SceneCamera makeSceneCamera(const float3x4& world, const CameraComponent& cam, f32 aspect) noexcept;

TE_API Entity createCamera(Registry& reg, const char* name, const CameraComponent& cam = CameraComponent{},
                           Entity parent = kNullEntity);
// Camera primary dau tien (kNullEntity neu khong co).
TE_API Entity primaryCamera(const Registry& reg);
// false = entity khong co CameraComponent/WorldTransform.
TE_API bool buildSceneCamera(const Registry& reg, Entity cam, f32 aspect, renderer::SceneCamera& out);

} // namespace te::world
