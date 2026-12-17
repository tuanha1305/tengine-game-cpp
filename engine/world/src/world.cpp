#include <te/world/world.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::world {

WorldSystem::~WorldSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool WorldSystem::init(const WorldConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("world", "init");
    return true;
}

void WorldSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("world", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void WorldSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::world
