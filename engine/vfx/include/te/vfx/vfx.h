#pragma once
// Module vfx: particle sim (SoA jobs), ubershader VFX, fill budget (docs/02 §4.9)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::renderer te::world
#include <te/core/types.h>

namespace te::vfx {

struct VfxConfig {
    u32 reserved = 0;
};

struct VfxStats {
    u64 updates = 0;
};

class VfxSystem {
public:
    VfxSystem() = default;
    ~VfxSystem();
    TE_NONCOPYABLE(VfxSystem);

    bool init(const VfxConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const VfxStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "vfx"; }

private:
    VfxConfig m_config;
    VfxStats m_stats;
    bool m_initialized = false;
};

} // namespace te::vfx
