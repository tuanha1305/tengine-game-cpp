#include <te/resource/resource.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::resource {

ResourceSystem::~ResourceSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool ResourceSystem::init(const ResourceConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("resource", "init");
    return true;
}

void ResourceSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("resource", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void ResourceSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::resource
