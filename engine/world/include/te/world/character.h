#pragma once
// Nhan vat di chuyen (docs/02 §4.6/§4.8): NavAgent di theo duong Detour, CharacterBody dua qua capsule controller tren
// CollisionMesh (hoac bam navmesh khi zone khong co collision), Locomotion doi clip idle/walk/run theo toc do.
// He thong chay trong WorldSystem::update truoc updateTransforms.
#include <te/physics/character_controller.h>
#include <te/physics/navmesh.h>
#include <te/world/components.h>
#include <te/world/entity.h>

namespace te::renderer {
class SceneRenderer;
}

namespace te::world {

struct ZonePhysics {
    const physics::CollisionMesh* collision = nullptr; // null = khong co
    const nav::NavMesh* navmesh = nullptr;             // null = khong co
    f32 gravity = 20.0f;                               // m/s^2
};

struct CharacterStats {
    u32 agents = 0, moving = 0, arrived = 0; // arrived: toi dich trong update nay
    u32 pathsFailed = 0;
    u32 clipChanges = 0;
};

// Dat dich: tim duong tren navmesh tu vi tri hien tai -> target (gan nhat tren navmesh). false = khong co duong /
// khong co navmesh (khi khong co navmesh thi di thang).
TE_API bool navigateTo(Registry& reg, Entity e, const ZonePhysics& zone, float3 target);
TE_API void stopAgent(Registry& reg, Entity e);
// Di chuyen moi NavAgent + CharacterBody: huong -> van toc -> capsule/navmesh -> LocalTransform (position + yaw).
TE_API void updateAgents(Registry& reg, const ZonePhysics& zone, f32 dt, CharacterStats& stats);
// Doi clip theo Locomotion.speed cho entity co SceneInstance (renderer co the null: chi doi state).
TE_API void updateLocomotion(Registry& reg, renderer::SceneRenderer* renderer, CharacterStats& stats);
// Yaw (quanh +Y) de -Z cuc bo nhin theo dir (XZ).
TE_API f32 yawFromDirection(float3 dir) noexcept;
TE_API f32 yawOf(const quat& q) noexcept;

} // namespace te::world
