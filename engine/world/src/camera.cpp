#include <te/world/camera.h>

#include <te/core/math/math.h>
#include <te/world/transform.h>

namespace te::world {

void OrbitRig::rotate(f32 dYaw, f32 dPitch) noexcept {
    yaw += dYaw;
    pitch = clamp(pitch + dPitch, minPitch, maxPitch);
}

void OrbitRig::zoom(f32 amount) noexcept {
    if (walk) {
        target.y += amount * 0.5f;
    } else {
        distance = clamp(distance * (1.0f - amount * 0.1f), minDistance, maxDistance);
    }
}

float3 OrbitRig::forwardXZ() const noexcept {
    const float3 f(-te::sin(yaw), 0.0f, -te::cos(yaw));
    return normalize(f);
}

void OrbitRig::pan(f32 forward, f32 right) noexcept {
    const float3 f = forwardXZ();
    const float3 r = normalize(cross(f, float3::unitY()));
    target += f * forward + r * right;
}

float3 OrbitRig::eye() const noexcept {
    if (walk) return target;
    const float3 toEye{te::cos(pitch) * te::sin(yaw), te::sin(pitch), te::cos(pitch) * te::cos(yaw)};
    return target + toEye * distance;
}

LocalTransform OrbitRig::transform() const noexcept {
    const float3 toEye{te::cos(pitch) * te::sin(yaw), te::sin(pitch), te::cos(pitch) * te::cos(yaw)};
    const float3 e = eye();
    const float3 look = walk ? target - toEye : target;
    return lookTransform(e, look);
}

quat lookRotation(float3 forward, float3 up) noexcept {
    const f32 fl = length(forward);
    if (fl < 1e-6f) return quat::identity();
    const float3 f = forward / fl;
    float3 r = cross(f, up);
    if (length(r) < 1e-6f) { // nhin thang len/xuong: chon up khac
        r = cross(f, te::abs(f.y) < 0.9f ? float3::unitY() : float3::unitX());
    }
    r = normalize(r);
    const float3 u = cross(r, f);
    // cot: right, up, back (-forward) -> ma tran xoay, quaternion
    float3x4 m;
    m.r[0] = float4(r.x, u.x, -f.x, 0.0f);
    m.r[1] = float4(r.y, u.y, -f.y, 0.0f);
    m.r[2] = float4(r.z, u.z, -f.z, 0.0f);
    return quatFromRotation(m);
}

LocalTransform lookTransform(float3 eye, float3 target, float3 up) noexcept {
    LocalTransform t;
    t.position = eye;
    t.rotation = lookRotation(target - eye, up);
    return t;
}

renderer::SceneCamera makeSceneCamera(const float3x4& world, const CameraComponent& cam, f32 aspect) noexcept {
    renderer::SceneCamera sc;
    const float3 eye = world.translation();
    const float3 f = normalize(world.column(2) * -1.0f);
    const float3 u = normalize(world.column(1));
    sc.view = float4x4::lookAt(eye, eye + f, u);
    sc.proj = float4x4::perspectiveReverseZInfinite(cam.fovYRad, aspect > 0.0f ? aspect : 1.0f, cam.nearZ);
    sc.position = eye;
    sc.tanHalfFovY = te::tan(cam.fovYRad * 0.5f);
    return sc;
}

Entity createCamera(Registry& reg, const char* name, const CameraComponent& cam, Entity parent) {
    const Entity e = createTransformEntity(reg, name, parent);
    reg.emplace<CameraComponent>(e, cam);
    return e;
}

Entity primaryCamera(const Registry& reg) {
    for (Entity e : reg.view<CameraComponent>()) {
        if (reg.get<CameraComponent>(e).primary) return e;
    }
    return kNullEntity;
}

bool buildSceneCamera(const Registry& reg, Entity cam, f32 aspect, renderer::SceneCamera& out) {
    if (!reg.valid(cam)) return false;
    const CameraComponent* c = reg.try_get<CameraComponent>(cam);
    const WorldTransform* w = reg.try_get<WorldTransform>(cam);
    if (!c || !w) return false;
    out = makeSceneCamera(w->matrix, *c, aspect);
    return true;
}

} // namespace te::world
