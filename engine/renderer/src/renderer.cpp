#include <te/renderer/renderer.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::renderer {

RendererSystem::~RendererSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool RendererSystem::init(const RendererConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("renderer", "init");
    return true;
}

void RendererSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("renderer", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void RendererSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::renderer
