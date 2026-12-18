// world: Zone (zone.h) - loadZone mount pak theo manifest + scene + NPC + vat ly + am thanh, zone phu, unloadZone tra
// pak, switchZone (chuyen canh) giu zone cu den khi zone moi san sang. Fixture: ground.manifest/ground.pak (ctest
// te_cooker_ground_spawns), null device, nap dong bo (khong job).
#include <te/platform/platform.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>
#include <te/world/world.h>

#include <doctest/doctest.h>

#include <cstdio>

using namespace te;
using namespace te::world;

TEST_CASE("world: zone - loadZone/unloadZone/switchZone qua manifest (ground.pak, null device)") {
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
    CHECK(res.paksMounted() == 0);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    REQUIRE(r.init(dev, &res, cfg));
    WorldSystem w;
    REQUIRE(w.init(WorldConfig{}));
    w.attachRenderer(&r, &res);

    // Zone chinh: mount pak, scene, NPC (bang spawn 4, 1 theo nhiem vu -> khong nguon quest = 3), collision/navmesh
    ZoneDesc zd;
    zd.name = "ground";
    const ZoneHandle z1 = w.loadZone(zd);
    REQUIRE(z1.isValid());
    const ZoneInfo* i1 = w.zone(z1);
    REQUIRE(i1);
    CHECK(i1->primary);
    CHECK(i1->mounted);
    CHECK(res.paksMounted() == 1);
    CHECK(i1->scene.isValid());
    CHECK(w.registry().valid(i1->entity));
    CHECK(i1->npcs == 3);
    CHECK(w.stats().npcs == 3);
    CHECK(i1->physics);
    CHECK_FALSE(i1->audio); // chua attachAudio
    CHECK(w.primaryZone() == z1);
    CHECK(w.findZone("ground") == z1);
    CHECK_FALSE(w.findZone("khong_co").isValid());
    CHECK(w.zoneCount() == 1);
    r.waitScene();
    CHECK(w.isZoneReady(z1));
    // NPC la con cua entity zone -> go zone go ca NPC
    const Entity npcRoot = w.npcRoot();
    REQUIRE(valid(npcRoot));
    CHECK(w.registry().get<Hierarchy>(npcRoot).parent == i1->entity);

    // Zone phu (ke ben) dat lech 100 m: cung pak (dem mount +1), khong NPC/vat ly; NPC zone chinh giu nguyen
    ZoneDesc z2d;
    z2d.name = "ground";
    z2d.primary = false;
    z2d.root.position = float3(100.0f, 0.0f, 0.0f);
    const ZoneHandle z2 = w.loadZone(z2d);
    REQUIRE(z2.isValid());
    CHECK(w.zoneCount() == 2);
    CHECK(res.paksMounted() == 1);
    CHECK_FALSE(w.zone(z2)->primary);
    CHECK(w.zone(z2)->npcs == 0);
    CHECK(w.stats().npcs == 3);
    CHECK(w.primaryZone() == z1);
    CHECK(r.sceneBounds(w.zone(z2)->scene).center().x == doctest::Approx(r.sceneBounds(i1->scene).center().x + 100.0f));
    CHECK(w.unloadZone(z2));
    CHECK_FALSE(w.unloadZone(z2)); // handle da het han
    CHECK(w.zone(z2) == nullptr);
    CHECK(w.zoneCount() == 1);
    res.update(0.0f);
    CHECK(res.paksMounted() == 1); // zone chinh van giu pak

    // Khong co trong manifest -> that bai, khong doi trang thai
    ZoneDesc bad;
    bad.name = "khong_co";
    CHECK_FALSE(w.loadZone(bad).isValid());
    CHECK(w.zoneCount() == 1);

    // Chuyen canh: zone moi (cung ten, dat lech) thanh chinh; zone cu giu den khi scene moi san sang roi update() go
    ZoneDesc z3d;
    z3d.name = "ground";
    z3d.root.position = float3(0.0f, 0.0f, 200.0f);
    const ZoneHandle z3 = w.switchZone(z3d);
    REQUIRE(z3.isValid());
    CHECK(w.stats().zoneSwitching); // scene moi chua san sang (upload o frame/waitScene) -> zone cu van con
    CHECK(w.zoneCount() == 2);
    CHECK(w.zone(z1)->pendingUnload);
    w.update(0.016f);
    CHECK(w.stats().zoneSwitching);
    r.waitScene();
    w.update(0.016f);
    CHECK_FALSE(w.stats().zoneSwitching);
    CHECK(w.zoneCount() == 1);
    CHECK(w.zone(z1) == nullptr);
    CHECK(w.primaryZone() == z3);
    CHECK(w.zone(z3)->primary);
    CHECK(w.zone(z3)->npcs == 3);
    CHECK(w.stats().npcs == 3);
    CHECK(w.stats().zoneSwitches == 1);
    CHECK(w.stats().zoneLoads == 3);
    CHECK(w.stats().zoneUnloads == 2);
    CHECK_FALSE(w.registry().valid(npcRoot)); // NPC cu da go theo zone cu
    // NPC moi nam duoi zone moi -> WorldTransform = root zone x vi tri spawn (update() da dong bo root cho renderer)
    const Entity npcRoot3 = w.npcRoot();
    REQUIRE(valid(npcRoot3));
    CHECK(w.registry().get<Hierarchy>(npcRoot3).parent == w.zone(z3)->entity);
    const Entity npc0 = w.registry().get<Hierarchy>(npcRoot3).firstChild;
    REQUIRE(valid(npc0));
    CHECK(w.registry().get<WorldTransform>(npc0).position().z ==
          doctest::Approx(w.registry().get<LocalTransform>(npc0).position.z + 200.0f));
    CHECK(r.sceneRoot(w.registry().get<SceneInstance>(npc0).handle).translation().z ==
          doctest::Approx(w.registry().get<LocalTransform>(npc0).position.z + 200.0f));
    res.update(0.0f);
    CHECK(res.paksMounted() == 1);

    w.shutdown();
    CHECK(w.zoneCount() == 0);
    res.update(0.0f);
    CHECK(res.paksMounted() == 0); // zone cuoi tra pak
    r.shutdown();
    res.shutdown();
    rhi::destroyDevice(dev);
}
