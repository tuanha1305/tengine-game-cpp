#include <te/runtime/engine.h>

namespace te {

namespace {
CVarInt g_cvFixedHz("sim.fixedHz", 20, "Tan so fixed update (Hz), khop tick server", CVar_Saved);
CVarBool g_cvLogFrameStats("dbg.logFrameStats", false, "Log thong ke moi 120 frame", CVar_Cheat);
} // namespace

Engine::~Engine() {
    if (m_initialized) {
        shutdown();
    }
}

bool Engine::init(const EngineConfig& cfg, IGame& game) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_game = &game;
    m_deviceInfo = platform::queryDeviceInfo();
    TE_LOG_INFO("engine", "%s | platform=%s cores=%u ram=%llu MB", cfg.appName, m_deviceInfo.platformName,
                m_deviceInfo.logicalCores, static_cast<unsigned long long>(m_deviceInfo.totalRamBytes >> 20));

    if (!m_jobs.init(cfg.jobs)) {
        TE_LOG_ERROR("engine", "JobSystem init that bai");
        return false;
    }
    for (LinearAllocator*& arena : m_frameArena) {
        arena = systemAllocator().create<LinearAllocator>(MemTag::Core, systemAllocator(), cfg.frameArenaBytes,
                                                          MemTag::Core);
    }

    m_device = rhi::createDevice(cfg.device);
    if (!m_device) {
        TE_LOG_ERROR("engine", "Khong tao duoc RHI device (%s)", rhi::backendName(cfg.device.backend));
        return false;
    }
    TE_LOG_INFO("engine", "RHI: %s | gpu='%s' compute=%d subpass=%d memoryless=%d astc=%d etc2=%d",
                rhi::backendName(m_device->caps().backend), m_device->caps().gpuName, m_device->caps().compute,
                m_device->caps().subpassInput, m_device->caps().memorylessAttachment, m_device->caps().astc,
                m_device->caps().etc2);

    bool ok = true;
    ok = ok && m_resources.init({});
    ok = ok && m_renderer.init({});
    ok = ok && m_world.init({});
    ok = ok && m_animation.init({});
    ok = ok && m_physics.init({});
    ok = ok && m_vfx.init({});
    ok = ok && m_audio.init({});
    ok = ok && m_ui.init(m_device, &m_resources, {});
    ok = ok && m_script.init({});
    ok = ok && m_net.init({});
    if (!ok) {
        TE_LOG_ERROR("engine", "Khoi tao he thong con that bai");
        return false;
    }

    m_clock.fixedStep = 1.0f / static_cast<f32>(g_cvFixedHz.get() > 0 ? g_cvFixedHz.get() : 20);
    m_clock.start();
    m_initialized = true;

    if (!m_game->onInit(*this)) {
        TE_LOG_ERROR("engine", "IGame::onInit that bai");
        return false;
    }
    return true;
}

void Engine::shutdown() {
    if (!m_initialized) {
        return;
    }
    if (m_game) {
        m_game->onShutdown(*this);
    }
    m_device->waitIdle();
    m_net.shutdown();
    m_script.shutdown();
    m_ui.shutdown();
    m_audio.shutdown();
    m_vfx.shutdown();
    m_physics.shutdown();
    m_animation.shutdown();
    m_world.shutdown();
    m_renderer.shutdown();
    m_resources.shutdown();
    rhi::destroyDevice(m_device);
    m_device = nullptr;
    for (LinearAllocator*& arena : m_frameArena) {
        systemAllocator().destroy(arena, MemTag::Core);
        arena = nullptr;
    }
    m_jobs.shutdown();
    m_initialized = false;

    const MemStats& ms = memStats();
    TE_LOG_INFO("engine", "shutdown. mem total=%lld B peak=%lld B", static_cast<long long>(ms.totalBytes.load()),
                static_cast<long long>(ms.peakBytes.load()));
}

void Engine::postAppEvent(AppEvent e) {
    if (m_game) {
        m_game->onAppEvent(*this, e);
    }
    if (e == AppEvent::Quit) {
        m_quitRequested = true;
    }
}

bool Engine::runFrame() {
    TE_ASSERT(m_initialized);
    if (m_quitRequested) {
        return false;
    }
    const Stopwatch frameSw;
    const u32 steps = m_clock.tick();
    LinearAllocator& arena = frameArena();
    arena.reset();

    // 1. Input / net (poll)
    m_net.update(m_clock.delta);

    // 2. Fixed-step simulation
    for (u32 i = 0; i < steps; ++i) {
        m_physics.update(m_clock.fixedStep);
        m_game->onFixedUpdate(*this, m_clock.fixedStep);
    }

    // 3. Per-frame update
    m_script.update(m_clock.delta);
    m_world.update(m_clock.delta);
    m_animation.update(m_clock.delta);
    m_vfx.update(m_clock.delta);
    {
        u32 uiW = 0, uiH = 0;
        m_device->swapchainSize(uiW, uiH);
        m_ui.update(m_clock.delta, uiW, uiH);
    }
    m_audio.update(m_clock.delta);
    m_game->onUpdate(*this, m_clock.delta, m_clock.alpha);
    m_resources.update(m_clock.delta);
    const f64 updateMs = frameSw.elapsedMs();

    // 4. Extract -> FrameData (double buffer; render thread se doc o Phase 0)
    m_game->onExtract(*this);

    // 5. Render (hien tai cung thread)
    const Stopwatch renderSw;
    render();
    m_stats.renderMs = renderSw.elapsedMs();

    m_stats.updateMs = updateMs;
    m_stats.frameMs = frameSw.elapsedMs();
    m_stats.fixedStepsLastFrame = steps;
    m_stats.frameIndex = m_clock.frameIndex;
    if (arena.peak() > m_stats.frameArenaPeak) {
        m_stats.frameArenaPeak = arena.peak();
    }
    if (g_cvLogFrameStats.get() && (m_clock.frameIndex % 120) == 0) {
        TE_LOG_INFO("engine", "frame %llu: %.2f ms (update %.2f, render %.2f) steps=%u draws=%u arenaPeak=%zu",
                    static_cast<unsigned long long>(m_clock.frameIndex), m_stats.frameMs, m_stats.updateMs,
                    m_stats.renderMs, steps, m_device->stats().drawCalls, m_stats.frameArenaPeak);
    }
    return !m_quitRequested;
}

void Engine::render() {
    if (!m_device->beginFrame()) {
        return; // surface lost / minimized
    }
    m_renderer.update(m_clock.delta);
    rhi::CommandList* cmd = m_device->beginCommandList();
    rhi::ColorAttachment color;
    color.texture = m_device->swapchainTexture();
    color.load = rhi::LoadOp::Clear;
    color.store = rhi::StoreOp::Store;
    color.clear.color[0] = 0.05f;
    color.clear.color[1] = 0.05f;
    color.clear.color[2] = 0.08f;
    rhi::RenderPassDesc pass;
    pass.colors = Span<const rhi::ColorAttachment>(&color, 1);
    pass.debugName = "main";
    cmd->pushDebugGroup("main");
    cmd->beginRenderPass(pass);
    // Phase 1: RenderGraph thuc thi cac pass o day.
    cmd->endRenderPass();
    cmd->popDebugGroup();
    rhi::CommandList* lists[] = {cmd};
    m_device->submit(Span<rhi::CommandList* const>(lists, 1));
    m_device->endFrame();
}

} // namespace te
