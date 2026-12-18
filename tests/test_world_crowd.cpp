// world: Crowd (crowd.h) - dam dong nhan vat prefab di lang thang tren navmesh quanh 1 tam. Fixture: ground.manifest/
// ground.pak (ctest te_cooker_ground_spawns: dat 40 x 40 m, navmesh, prefab Fox), null device.
#include <te/platform/platform.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>
#include <te/world/crowd.h>
#include <te/world/world.h>
#include <doctest/doctest.h>
#include <cstdio>
using namespace te;
using namespace te::world;

TEST_CASE("world: crowd - 8 Fox di lang thang trong ban kinh, nghi/di, despawn (ground.pak, null device)") {
    char path[512];
    std::snprintf(path, sizeof(path), "%s/cooked_test/ground_spawns/ground.manifest", TE_TEST_BINARY_DIR);
    if (!platform::fileExists(path)) {
        MESSAGE("bo qua: chua co ", path, " (chay ctest te_cooker_ground_spawns truoc)");
        return;
    }
    rhi::DeviceDesc dd;
    dd.backend = rhi::Backend::Null;
    rhi::Device* dev = rhi::createDevice(dd);
    REQUIRE(dev);
    resource::ResourceSystem res;
    REQUIRE(res.init(resource::ResourceConfig{}));
    REQUIRE(res.loadManifest(path));
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    REQUIRE(r.init(dev, &res, cfg));
    WorldSystem w;
    REQUIRE(w.init(WorldConfig{}));
    w.attachRenderer(&r, &res);
    ZoneDesc zd;
    zd.name = "ground";
    const ZoneHandle z = w.loadZone(zd);
    REQUIRE(z.isValid());
    REQUIRE(w.zone(z)->physics);
    r.waitScene();
    w.update(0.0f); // stats().entities tinh trong update()
    const u32 before = w.stats().entities;

    Crowd crowd;
    const char* prefabs[] = {"Fox", "khong_co_prefab"};
    CrowdDesc cd;
    cd.prefabs = Span<const char* const>(prefabs, 2);
    cd.count = 8;
    cd.center = float3(0.0f, 0.0f, 0.0f);
    cd.radius = 12.0f;
    cd.idleMinSec = 0.05f;
    cd.idleMaxSec = 0.3f;
    cd.speedMin = 3.0f;
    cd.speedMax = 4.0f;
    cd.seed = 7;
    CHECK(crowd.spawn(w, cd) == 4); // prefab thieu -> 4 that bai
    CHECK(crowd.stats().members == 4);
    CHECK(crowd.stats().spawnFails == 4);
    CHECK(crowd.active());
    w.update(0.0f);
    CHECK(w.stats().entities >= before + 4);
    for (const CrowdMember& m : crowd.members()) {
        REQUIRE(w.registry().valid(m.entity));
        CHECK(w.registry().all_of<NavAgent, Locomotion, CharacterBody>(m.entity));
        const float3 p = w.registry().get<LocalTransform>(m.entity).position;
        CHECK(p.x * p.x + p.z * p.z <= 12.0f * 12.0f + 1.0f);
        CHECK(p.y == doctest::Approx(0.0f).epsilon(0.5)); // bam dat y=0 (hoac san y=1)
    }
    // 20 s mo phong 30 Hz: co luc di, co luc nghi; luon trong ban kinh (+ 3 m duong navmesh)
    u32 sawMoving = 0, sawIdle = 0;
    f32 maxDist = 0.0f;
    for (u32 i = 0; i < 600; ++i) {
        crowd.update(w, 1.0f / 30.0f);
        w.update(1.0f / 30.0f);
        if (crowd.stats().moving) ++sawMoving;
        if (crowd.stats().idle) ++sawIdle;
        for (const CrowdMember& m : crowd.members()) {
            const float3 p = w.registry().get<LocalTransform>(m.entity).position;
            maxDist = max(maxDist, te::sqrt(p.x * p.x + p.z * p.z));
        }
    }
    CHECK(sawMoving > 100);
    CHECK(sawIdle > 10);
    CHECK(crowd.stats().paths >= 8);
    CHECK(maxDist <= 15.0f);
    CHECK(crowd.stats().updateMs < 5.0);
    MESSAGE("crowd: ", crowd.stats().paths, " duong, ", crowd.stats().pathFails, " khong duong, xa nhat ", maxDist, " m");
    // despawn tra entity
    crowd.despawn(w);
    CHECK_FALSE(crowd.active());
    CHECK(crowd.stats().members == 0);
    w.update(0.0f);
    CHECK(w.stats().entities == before);
    // spawn lai roi go zone -> entity bi go ngoai, update tu bo khoi danh sach
    CHECK(crowd.spawn(w, cd) == 4);
    CHECK(w.unloadZone(z));
    crowd.despawn(w);
    w.shutdown();
    r.shutdown();
    res.shutdown();
    rhi::destroyDevice(dev);
}
