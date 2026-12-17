#pragma once
// Module world: Zone -> Cell, EnTT registry, transform hierarchy, spatial index, prefab (docs/02 §4.6)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::resource te::renderer
#include <te/core/types.h>

namespace te::world {

struct WorldConfig {
    u32 reserved = 0;
};

struct WorldStats {
    u64 updates = 0;
};

class WorldSystem {
public:
    WorldSystem() = default;
    ~WorldSystem();
    TE_NONCOPYABLE(WorldSystem);

    bool init(const WorldConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const WorldStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "world"; }

private:
    WorldConfig m_config;
    WorldStats m_stats;
    bool m_initialized = false;
};

} // namespace te::world
