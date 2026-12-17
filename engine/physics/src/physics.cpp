#include <te/physics/physics.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::physics {

PhysicsSystem::~PhysicsSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool PhysicsSystem::init(const PhysicsConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("physics", "init");
    return true;
}

void PhysicsSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("physics", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void PhysicsSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::physics
