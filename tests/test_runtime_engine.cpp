#include <doctest/doctest.h>
#include <te/runtime/engine.h>

using namespace te;

namespace {
struct TestGame final : IGame {
    u32 inits = 0, fixed = 0, updates = 0, extracts = 0, shutdowns = 0;
    bool onInit(Engine&) override {
        ++inits;
        return true;
    }
    void onShutdown(Engine&) override { ++shutdowns; }
    void onFixedUpdate(Engine&, f32) override { ++fixed; }
    void onUpdate(Engine& e, f32, f32) override {
        ++updates;
        // frame arena: cap phat tam, reset moi frame
        void* p = e.frameArena().alloc(1024, 16, MemTag::Game);
        CHECK(p != nullptr);
    }
    void onExtract(Engine&) override { ++extracts; }
    void onLowMemory(Engine&, MemoryPressure) override {}
    void onAppEvent(Engine&, AppEvent) override {}
};
} // namespace

TEST_CASE("Engine: init, run frames, shutdown") {
    TestGame game;
    Engine engine;
    EngineConfig cfg;
    cfg.device.backend = rhi::Backend::Null;
    cfg.jobs.workerCount = 2;
    cfg.frameArenaBytes = 64 * 1024;
    REQUIRE(engine.init(cfg, game));
    CHECK(game.inits == 1);
    for (int i = 0; i < 10; ++i) {
        CHECK(engine.runFrame());
    }
    CHECK(game.updates == 10);
    CHECK(game.extracts == 10);
    CHECK(engine.stats().frameIndex == 10);
    CHECK(engine.stats().frameArenaPeak >= 1024);
    CHECK(engine.device().stats().renderPasses == 1);
    engine.requestQuit();
    CHECK_FALSE(engine.runFrame());
    engine.shutdown();
    CHECK(game.shutdowns == 1);
}
