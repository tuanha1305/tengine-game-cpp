#pragma once
// Dam dong (roadmap 65, sample 20_town): N nhan vat prefab di lang thang tren navmesh quanh 1 tam (thanh pho dong,
// do hieu nang skinned + anim LOD). Moi thanh vien = WorldSystem::createCharacter (CharacterBody + NavAgent +
// Locomotion idle/walk/run) + trang thai nghi/di: nghi idleMin..idleMax giay -> chon diem ngau nhien trong ban kinh ->
// moveTo (navmesh) -> toi noi (NavAgent het duong) -> nghi. Khong co AI khac; MMO that dieu khien qua replication.
#include <te/core/containers/vector.h>
#include <te/core/math/all.h>
#include <te/core/types.h>
#include <te/world/entity.h>

namespace te::world {

class WorldSystem;

struct CrowdDesc {
    Span<const char* const> prefabs; // "scenes/<prefab>" (+ "animations/<prefab>/idle|walk|run" neu co); chon vong tron
    u32 count = 60;
    float3 center;                 // tam vung (y ~ mat dat; createCharacter bam nen/navmesh)
    f32 radius = 30.0f;            // ban kinh dat ban dau va chon diem den (XZ)
    f32 speedMin = 1.0f, speedMax = 2.2f;      // m/s (duoi runSpeed -> clip walk)
    f32 idleMinSec = 1.0f, idleMaxSec = 5.0f;  // nghi giua 2 lan di
    f32 walkSpeed = 0.5f, runSpeed = 3.5f;     // nguong clip (Locomotion)
    u32 seed = 1;
    const char* namePrefix = "dan"; // ten entity "<prefix>_<i>"
};

struct CrowdStats {
    u32 members = 0, moving = 0, idle = 0;
    u32 paths = 0, pathFails = 0, spawnFails = 0; // tong
    f64 updateMs = 0.0;
};

struct CrowdMember {
    Entity entity = kNullEntity;
    f32 idleLeft = 0.0f; // giay con nghi (state 0)
    f32 speed = 1.5f;
    u8 state = 0; // 0 nghi, 1 dang di
};

class Crowd {
public:
    Crowd() = default;
    ~Crowd() = default;
    TE_NONCOPYABLE(Crowd);

    // Tao thanh vien (despawn truoc neu dang co). Tra ve so tao duoc; prefab thieu trong pak -> spawnFails.
    TE_API u32 spawn(WorldSystem& world, const CrowdDesc& desc);
    // Moi frame (truoc WorldSystem::update): het nghi -> chon diem + moveTo; het duong -> nghi.
    TE_API void update(WorldSystem& world, f32 dt);
    TE_API void despawn(WorldSystem& world);
    Span<const CrowdMember> members() const noexcept { return m_members.span(); }
    const CrowdStats& stats() const noexcept { return m_stats; }
    bool active() const noexcept { return !m_members.empty(); }

private:
    f32 rand01();
    bool pickTarget(WorldSystem& world, CrowdMember& m);

    Vector<CrowdMember> m_members;
    CrowdStats m_stats;
    float3 m_center;
    f32 m_radius = 30.0f, m_idleMin = 1.0f, m_idleMax = 5.0f;
    u32 m_rng = 1;
};

} // namespace te::world
