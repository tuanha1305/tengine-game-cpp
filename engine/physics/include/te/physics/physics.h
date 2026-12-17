#pragma once
// Module physics: collision core (capsule/heightfield/BVH), Recast/Detour nav; Jolt tuy chon (docs/02 §4.8)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::world
#include <te/core/types.h>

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
