// ScriptSystem (Luau): bien dich/chay, loi, sandbox, binding te.*, timer, hook, ngan sach, hot-reload file, world binding,
// bytecode tu asset Script trong ground.pak (fixture cooker).
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>
#include <te/resource/resource.h>
#include <te/script/script.h>
#include <te/world/world.h>

#include <doctest/doctest.h>

#include <cstdio>
#include <cstring>

using namespace te;
using namespace te::script;

TEST_CASE("script: bien dich") {
    Vector<u8> bc;
    char err[256] = "";
    CHECK(compileSource("return 1 + 1", 0, bc, err, sizeof(err)));
    CHECK(bc.size() > 4);
    CHECK_FALSE(compileSource("local x = = 1", 0, bc, err, sizeof(err)));
    CHECK(std::strlen(err) > 0);
    CHECK(hashSource("a", 1) != hashSource("b", 1));
}

TEST_CASE("script: module, binding, timer, hook, loi, ngan sach") {
    ScriptSystem sys;
    ScriptConfig cfg;
    cfg.frameBudgetMs = 50.0f;
    REQUIRE(sys.init(cfg));
    SUBCASE("ham global + te.log + math") {
        const ModuleHandle m = sys.runSource("m1", R"(
            total = 0
            function add(a, b) total = a + b; te.log("tong", total) end
            v = vector.create(1, 2, 3)
        )");
        REQUIRE(m.isValid());
        CHECK(sys.callFunction(m, "add", Span<const f64>(std::initializer_list<f64>{2.0, 3.0}.begin(), 2)));
        CHECK_FALSE(sys.callFunction(m, "khongco"));
        CHECK(sys.stats().errors == 0);
    }
    SUBCASE("loi cu phap va loi runtime duoc bao, khong crash") {
        CHECK_FALSE(sys.runSource("bad", "local = 1").isValid());
        CHECK(sys.stats().errors == 1);
        const ModuleHandle m = sys.runSource("rt", "function boom() error('no') end");
        REQUIRE(m.isValid());
        CHECK_FALSE(sys.callFunction(m, "boom"));
        CHECK(sys.stats().errors == 2);
        CHECK(std::strstr(sys.lastError(), "no") != nullptr);
    }
    SUBCASE("sandbox: khong sua duoc thu vien chuan / global te; module co env rieng") {
        const ModuleHandle a = sys.runSource("a", "shared = 1; function tryBreak() string.format = nil end");
        REQUIRE(a.isValid());
        CHECK_FALSE(sys.callFunction(a, "tryBreak"));
        const ModuleHandle b = sys.runSource("b", "function hasShared() assert(shared == nil, 'env chung') end");
        REQUIRE(b.isValid());
        CHECK(sys.callFunction(b, "hasShared"));
    }
    SUBCASE("hook update + timer schedule/every/cancel") {
        const ModuleHandle m = sys.runSource("t", R"(
            ticks = 0; once = 0; rep = 0
            te.on("update", function(dt) ticks += 1 end)
            te.schedule(0.25, function() once += 1 end)
            local id = te.every(0.1, function() rep += 1 end)
            function stopRep() te.cancel(id) end
            function check(expectTicks, expectOnce, minRep)
                assert(ticks == expectTicks, "ticks " .. ticks)
                assert(once == expectOnce, "once " .. once)
                assert(rep >= minRep, "rep " .. rep)
            end
        )");
        REQUIRE(m.isValid());
        for (int i = 0; i < 5; ++i) sys.update(0.1f); // 0.5 s
        CHECK(sys.stats().hooks == 1);
        CHECK(sys.callFunction(m, "check", Span<const f64>(std::initializer_list<f64>{5.0, 1.0, 4.0}.begin(), 3)));
        CHECK(sys.callFunction(m, "stopRep"));
        sys.update(0.1f);
        CHECK(sys.stats().timers == 0); // schedule da chay, every da huy
        sys.unloadModule(m);
        CHECK(sys.stats().hooks == 0);
        CHECK(sys.emit("update", 0.1) == 0);
    }
    SUBCASE("nap lai module cung ten: hook cu bi go") {
        REQUIRE(sys.runSource("dup", "te.on('ping', function() end)").isValid());
        REQUIRE(sys.runSource("dup", "te.on('ping', function() end)").isValid());
        CHECK(sys.emit("ping") == 1);
        CHECK(sys.stats().modules == 1);
    }
    SUBCASE("ngan sach thoi gian: vong lap vo han bi ngat") {
        const ModuleHandle m = sys.runSource("inf", "function spin() while true do end end");
        REQUIRE(m.isValid());
        CHECK_FALSE(sys.callFunction(m, "spin"));
        CHECK(sys.stats().budgetBreaks == 1);
        CHECK(std::strstr(sys.lastError(), "ngan sach") != nullptr);
        // VM van dung duoc sau do
        CHECK(sys.runSource("after", "x = 1").isValid());
    }
    SUBCASE("cvar binding") {
        static CVarInt cv("test.scriptCvar", 3, "cvar test script");
        const ModuleHandle m = sys.runSource("cv", R"(
            function go()
                assert(te.cvar.get("test.scriptCvar") == 3)
                assert(te.cvar.set("test.scriptCvar", 7))
                assert(te.cvar.get("khong.co") == nil)
            end
        )");
        REQUIRE(m.isValid());
        CHECK(sys.callFunction(m, "go"));
        CHECK(cv.get() == 7);
    }
    sys.shutdown();
}

TEST_CASE("script: world binding (khong renderer)") {
    world::WorldSystem w;
    REQUIRE(w.init(world::WorldConfig{}));
    world::LocalTransform lt;
    lt.position = float3(1.0f, 2.0f, 3.0f);
    const world::Entity e = w.createEntity("muc_tieu", lt);
    ScriptSystem sys;
    REQUIRE(sys.init(ScriptConfig{}));
    sys.attachWorld(&w);
    const ModuleHandle m = sys.runSource("w", R"(
        function go()
            assert(te.world.player() == nil, "chua co nguoi choi")
            local e = te.world.find("muc_tieu")
            assert(e ~= nil, "find")
            local p = te.world.position(e)
            assert(p.x == 1 and p.y == 2 and p.z == 3, "position")
            assert(te.world.name(e) == "muc_tieu")
            assert(te.world.count() >= 1)
            assert(te.world.moveTo(e, vector.create(5, 0, 5)) == false, "khong co NavAgent")
            assert(te.world.position(999999) == nil)
        end
    )");
    REQUIRE(m.isValid());
    CHECK(sys.callFunction(m, "go"));
    CHECK(sys.stats().errors == 0);
    (void)e;
    sys.shutdown();
    w.shutdown();
}

TEST_CASE("script: hot-reload file nguon") {
    char path[512];
    std::snprintf(path, sizeof(path), "%s/script_reload_test.luau", TE_TEST_BINARY_DIR);
    const char* v1 = "function version() return 1 end";
    const char* v2 = "function version() return 2 end\nreloaded = (reloaded or 0) + 1\nte.on('reload', function() end)";
    REQUIRE(platform::writeFile(path, Span<const u8>(reinterpret_cast<const u8*>(v1), std::strlen(v1))));
    ScriptSystem sys;
    REQUIRE(sys.init(ScriptConfig{}));
    const ModuleHandle m = sys.watchSource("re", path, 0.01f);
    REQUIRE(m.isValid());
    // doi noi dung; mtime co the trung trong cung giay -> ghi roi cho 1 chut
    platform::sleepMs(30);
    REQUIRE(platform::writeFile(path, Span<const u8>(reinterpret_cast<const u8*>(v2), std::strlen(v2))));
    u32 reloads = 0;
    for (int i = 0; i < 200 && reloads == 0; ++i) {
        sys.update(0.02f);
        reloads = sys.stats().reloads;
        if (!reloads) platform::sleepMs(10);
    }
    CHECK(reloads == 1);
    CHECK(sys.stats().modules == 1);
    CHECK(sys.moduleValid(m) == false); // handle cu het han (module nap lai co gen moi)
    sys.shutdown();
}

TEST_CASE("script: bytecode tu ground.pak (fixture cooker)") {
    char path[512];
    std::snprintf(path, sizeof(path), "%s/cooked_test/ground_spawns/ground.pak", TE_TEST_BINARY_DIR);
    if (!platform::fileExists(path)) {
        MESSAGE("bo qua: chua co ", path, " (chay ctest te_cooker_ground_spawns truoc)");
        return;
    }
    resource::ResourceSystem res;
    REQUIRE(res.init(resource::ResourceConfig{}));
    REQUIRE(res.mountPak(path) >= 0);
    Vector<u8> blob;
    REQUIRE(res.loadBlob(resource::makeAssetId("scripts/hello"), blob, resource::AssetType::Script));
    const resource::ScriptView v = resource::ScriptView::parse(blob.span());
    REQUIRE(v.valid());
    CHECK(std::strcmp(v.name(), "hello") == 0);
    ScriptSystem sys;
    REQUIRE(sys.init(ScriptConfig{}));
    const ModuleHandle m = sys.loadModuleBlob(blob.span());
    REQUIRE(m.isValid());
    CHECK(sys.callFunction(m, "greet", Span<const f64>(std::initializer_list<f64>{21.0}.begin(), 1)));
    sys.update(0.016f);
    sys.update(0.016f);
    const ModuleHandle chk = sys.runSource("chk", "function go() end"); // module khac khong thay `updates`
    CHECK(chk.isValid());
    CHECK(sys.stats().errors == 0);
    sys.shutdown();
    res.shutdown();
}
