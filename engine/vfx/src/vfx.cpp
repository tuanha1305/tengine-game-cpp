#include <te/vfx/vfx.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::vfx {

VfxSystem::~VfxSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool VfxSystem::init(const VfxConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("vfx", "init");
    return true;
}

void VfxSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("vfx", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void VfxSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::vfx
