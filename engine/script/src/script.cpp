#include <te/script/script.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::script {

ScriptSystem::~ScriptSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool ScriptSystem::init(const ScriptConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("script", "init");
    return true;
}

void ScriptSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("script", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void ScriptSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::script
