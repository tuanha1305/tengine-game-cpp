#pragma once
// Module net: transport KCP/TCP, session crypto, protocol FlatBuffers (docs/02 §4.13)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::platform
#include <te/core/types.h>

namespace te::net {

struct NetConfig {
    u32 reserved = 0;
};

struct NetStats {
    u64 updates = 0;
};

class NetSystem {
public:
    NetSystem() = default;
    ~NetSystem();
    TE_NONCOPYABLE(NetSystem);

    bool init(const NetConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const NetStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "net"; }

private:
    NetConfig m_config;
    NetStats m_stats;
    bool m_initialized = false;
};

} // namespace te::net
