#include <te/net/net.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::net {

NetSystem::~NetSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool NetSystem::init(const NetConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("net", "init");
    return true;
}

void NetSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("net", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void NetSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::net
