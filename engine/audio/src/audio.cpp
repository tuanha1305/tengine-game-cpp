#include <te/audio/audio.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::audio {

AudioSystem::~AudioSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool AudioSystem::init(const AudioConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("audio", "init");
    return true;
}

void AudioSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_initialized = false;
    TE_LOG_DEBUG("audio", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void AudioSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

} // namespace te::audio
