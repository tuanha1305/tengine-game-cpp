#pragma once
// Engine facade + vong lap frame (docs/02 §3, §8). Gom cac he thong lai, chay main loop.
#include <te/animation/animation.h>
#include <te/audio/audio.h>
#include <te/core/core.h>
#include <te/net/net.h>
#include <te/physics/physics.h>
#include <te/platform/platform.h>
#include <te/renderer/renderer.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>
#include <te/script/script.h>
#include <te/ui/ui.h>
#include <te/vfx/vfx.h>
#include <te/world/world.h>

namespace te {

class Engine;

enum class MemoryPressure : u8 { Normal, Elevated, Critical, Emergency };
enum class AppEvent : u8 { Pause, Resume, SurfaceLost, SurfaceRecreated, LowMemory, Quit };

// Game framework implement; engine goi.
class IGame {
public:
    virtual ~IGame() = default;
    virtual bool onInit(Engine& engine) = 0;
    virtual void onShutdown(Engine& engine) = 0;
    virtual void onFixedUpdate(Engine& engine, f32 dt) = 0;           // sim tick
    virtual void onUpdate(Engine& engine, f32 dt, f32 alpha) = 0;     // moi frame
    virtual void onExtract(Engine& engine) = 0;                       // bo sung du lieu render
    virtual void onLowMemory(Engine& engine, MemoryPressure level) = 0;
    virtual void onAppEvent(Engine& engine, AppEvent event) = 0;
};

struct EngineConfig {
    rhi::DeviceDesc device;
    JobSystem::Config jobs;
    f32 fixedStepHz = 20.0f;
    usize frameArenaBytes = 4u * 1024u * 1024u; // 4 MB/frame arena (x2 double buffer)
    const char* appName = "TienEngine";
};

struct EngineStats {
    f64 frameMs = 0.0, updateMs = 0.0, renderMs = 0.0;
    u32 fixedStepsLastFrame = 0;
    u64 frameIndex = 0;
    usize frameArenaPeak = 0;
};

class Engine {
public:
    Engine() = default;
    ~Engine();
    TE_NONCOPYABLE(Engine);

    bool init(const EngineConfig& cfg, IGame& game);
    void shutdown();
    // Chay 1 frame: input/net -> fixed updates -> update -> extract -> render -> present.
    bool runFrame();
    void requestQuit() { m_quitRequested = true; }
    bool quitRequested() const noexcept { return m_quitRequested; }
    void postAppEvent(AppEvent e);

    // Truy cap he thong
    JobSystem& jobs() { return m_jobs; }
    rhi::Device& device() { return *m_device; }
    resource::ResourceSystem& resources() { return m_resources; }
    renderer::RendererSystem& renderer() { return m_renderer; }
    world::WorldSystem& world() { return m_world; }
    animation::AnimationSystem& animation() { return m_animation; }
    physics::PhysicsSystem& physics() { return m_physics; }
    vfx::VfxSystem& vfx() { return m_vfx; }
    audio::AudioSystem& audio() { return m_audio; }
    ui::UiSystem& ui() { return m_ui; }
    script::ScriptSystem& script() { return m_script; }
    net::NetSystem& net() { return m_net; }
    LinearAllocator& frameArena() { return *m_frameArena[m_clock.frameIndex & 1]; }
    const FrameClock& clock() const { return m_clock; }
    const EngineStats& stats() const { return m_stats; }
    const EngineConfig& config() const { return m_config; }
    const platform::DeviceInfo& deviceInfo() const { return m_deviceInfo; }

private:
    void render();

    EngineConfig m_config;
    IGame* m_game = nullptr;
    platform::DeviceInfo m_deviceInfo;
    JobSystem m_jobs;
    rhi::Device* m_device = nullptr;
    LinearAllocator* m_frameArena[2] = {nullptr, nullptr};
    FrameClock m_clock;
    EngineStats m_stats;

    resource::ResourceSystem m_resources;
    renderer::RendererSystem m_renderer;
    world::WorldSystem m_world;
    animation::AnimationSystem m_animation;
    physics::PhysicsSystem m_physics;
    vfx::VfxSystem m_vfx;
    audio::AudioSystem m_audio;
    ui::UiSystem m_ui;
    script::ScriptSystem m_script;
    net::NetSystem m_net;

    bool m_initialized = false;
    bool m_quitRequested = false;
};

} // namespace te
