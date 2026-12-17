#pragma once
// Module animation: ozz-animation runtime, blend tree, anim LOD, skinning data, CharacterAssembler (docs/02 §4.7)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::resource
#include <te/core/types.h>

namespace te::animation {

struct AnimationConfig {
    u32 reserved = 0;
};

struct AnimationStats {
    u64 updates = 0;
};

class AnimationSystem {
public:
    AnimationSystem() = default;
    ~AnimationSystem();
    TE_NONCOPYABLE(AnimationSystem);

    bool init(const AnimationConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const AnimationStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "animation"; }

private:
    AnimationConfig m_config;
    AnimationStats m_stats;
    bool m_initialized = false;
};

} // namespace te::animation
