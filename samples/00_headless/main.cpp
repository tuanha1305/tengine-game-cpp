// Sample 00: chay engine headless (null RHI) N frame, in thong ke. Dung cho smoke test & CI.
#include <te/framework/mmo_client.h>

#include <cstdlib>

namespace {
struct HeadlessGame final : te::framework::MmoClientGame {
    using MmoClientGame::MmoClientGame;
    void onUpdate(te::Engine& engine, te::f32 dt, te::f32 alpha) override {
        MmoClientGame::onUpdate(engine, dt, alpha);
        if (engine.clock().frameIndex >= m_maxFrames) {
            engine.requestQuit();
        }
    }
    te::u64 m_maxFrames = 300;
};
} // namespace

int main(int argc, char** argv) {
    te::setLogLevel(te::LogLevel::Info);
    HeadlessGame game(te::framework::MmoClientConfig{});
    if (argc > 1) {
        game.m_maxFrames = static_cast<te::u64>(std::strtoull(argv[1], nullptr, 10));
    }
    te::CVarRegistry::set("dbg.logFrameStats", "true");

    te::Engine engine;
    te::EngineConfig cfg;
    cfg.appName = "sample_00_headless";
    cfg.device.backend = te::rhi::Backend::Null;
    cfg.device.width = 1280;
    cfg.device.height = 720;
    if (!engine.init(cfg, game)) {
        return 1;
    }
    while (engine.runFrame()) {
    }
    const te::EngineStats& st = engine.stats();
    TE_LOG_INFO("sample", "done: %llu frame, last frame %.3f ms, arena peak %zu B",
                static_cast<unsigned long long>(st.frameIndex), st.frameMs, st.frameArenaPeak);
    engine.shutdown();
    return 0;
}
