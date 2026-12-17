#include <te/ui/ui.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::ui {

UiSystem::~UiSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool UiSystem::init(const UiConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("ui", "init");
    return true;
}

void UiSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("ui", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void UiSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::ui
