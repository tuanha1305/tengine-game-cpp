#pragma once
// Module resource: AssetRegistry, VFS/pak, async loader, streaming budget, source class (docs/02 §4.5)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::platform
#include <te/core/types.h>

namespace te::resource {

struct ResourceConfig {
    u32 reserved = 0;
};

struct ResourceStats {
    u64 updates = 0;
};

class ResourceSystem {
public:
    ResourceSystem() = default;
    ~ResourceSystem();
    TE_NONCOPYABLE(ResourceSystem);

    bool init(const ResourceConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const ResourceStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "resource"; }

private:
    ResourceConfig m_config;
    ResourceStats m_stats;
    bool m_initialized = false;
};

} // namespace te::resource
