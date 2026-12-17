#pragma once
// Module renderer: RenderGraph, RenderWorld, culling, material/pipeline cache (docs/02 §4.4, docs/03)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::rhi te::resource
#include <te/core/types.h>

namespace te::renderer {

struct RendererConfig {
    u32 reserved = 0;
};

struct RendererStats {
    u64 updates = 0;
};

class RendererSystem {
public:
    RendererSystem() = default;
    ~RendererSystem();
    TE_NONCOPYABLE(RendererSystem);

    bool init(const RendererConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const RendererStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "renderer"; }

private:
    RendererConfig m_config;
    RendererStats m_stats;
    bool m_initialized = false;
};

} // namespace te::renderer
