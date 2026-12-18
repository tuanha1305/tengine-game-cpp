#pragma once
// Module physics: collision core (collision_mesh.h: BVH tam giac tinh; character_controller.h: capsule), navmesh Detour
// (navmesh.h). PhysicsSystem giu cau hinh + thong ke; du lieu zone (CollisionMesh/NavMesh) do world/ so huu theo zone.
// Phu thuoc cho phep: te::core te::resource (+ Detour).
#include <te/core/types.h>
#include <te/physics/character_controller.h>
#include <te/physics/collision_mesh.h>
#include <te/physics/navmesh.h>

namespace te::physics {

struct PhysicsConfig {
    u32 reserved = 0;
};

struct PhysicsStats {
    u64 updates = 0;
};

class PhysicsSystem {
public:
    PhysicsSystem() = default;
    ~PhysicsSystem();
    TE_NONCOPYABLE(PhysicsSystem);

    bool init(const PhysicsConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const PhysicsStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "physics"; }

private:
    PhysicsConfig m_config;
    PhysicsStats m_stats;
    bool m_initialized = false;
};

} // namespace te::physics
