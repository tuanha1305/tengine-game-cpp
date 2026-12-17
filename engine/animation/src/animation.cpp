#include <te/animation/animation.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::animation {

AnimationSystem::~AnimationSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool AnimationSystem::init(const AnimationConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("animation", "init");
    return true;
}

void AnimationSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("animation", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void AnimationSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::animation
