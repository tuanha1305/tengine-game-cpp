#pragma once
// Module audio: miniaudio engine, bus/voice pool, streaming BGM (docs/02 §4.10)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::platform te::resource
#include <te/core/types.h>

namespace te::audio {

struct AudioConfig {
    u32 reserved = 0;
};

struct AudioStats {
    u64 updates = 0;
};

class AudioSystem {
public:
    AudioSystem() = default;
    ~AudioSystem();
    TE_NONCOPYABLE(AudioSystem);

    bool init(const AudioConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const AudioStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "audio"; }

private:
    AudioConfig m_config;
    AudioStats m_stats;
    bool m_initialized = false;
};

} // namespace te::audio
