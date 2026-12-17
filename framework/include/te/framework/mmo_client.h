#pragma once
// Game Framework: MMO client stack (docs/02 §4.13). Skeleton; implement o Phase 3.
#include <te/runtime/engine.h>

namespace te::framework {

struct MmoClientConfig {
    const char* loginHost = "127.0.0.1";
    u16 loginPort = 7000;
    u32 interpBufferMs = 150; // snapshot interpolation
};

// IGame co san cac lop MMO: login/patch flow, replication, prediction. Game cu the ke thua.
class MmoClientGame : public IGame {
public:
    explicit MmoClientGame(const MmoClientConfig& cfg) : m_config(cfg) {}
    bool onInit(Engine& engine) override;
    void onShutdown(Engine& engine) override;
    void onFixedUpdate(Engine& engine, f32 dt) override;
    void onUpdate(Engine& engine, f32 dt, f32 alpha) override;
    void onExtract(Engine& engine) override;
    void onLowMemory(Engine& engine, MemoryPressure level) override;
    void onAppEvent(Engine& engine, AppEvent event) override;

    const MmoClientConfig& config() const { return m_config; }

protected:
    MmoClientConfig m_config;
    u64 m_fixedTicks = 0;
};

} // namespace te::framework
