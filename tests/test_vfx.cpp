// te::vfx: asset VfxEffect tu pak (fixture cooker --vfx), sim headless xac dinh (burst/rate/doi song/stop/tu giai phong),
// cay node kieu Effekseer (interval/con/parentDie/trigger/dyn/kill/easing/curve/ring/am thanh), ngan sach fill + throttle, cull,
// ve offscreen Vulkan (full-res overlay co depth + half-res composite).
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>
#include <te/vfx/vfx.h>

#include <doctest/doctest.h>

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace te;
using namespace te::vfx;

namespace {

bool groundPak(char* path, usize n) {
    std::snprintf(path, n, "%s/cooked_test/ground_spawns/ground.pak", TE_TEST_BINARY_DIR);
    if (!platform::fileExists(path)) {
        MESSAGE("bo qua: chua co ", path, " (chay ctest te_cooker_ground_spawns truoc)");
        return false;
    }
    return true;
}

renderer::SceneCamera testCamera(float3 eye, float3 target) {
    renderer::SceneCamera c;
    c.view = float4x4::lookAt(eye, target, float3::unitY());
    c.proj = float4x4::perspectiveReverseZInfinite(radians(60.0f), 1.0f, 0.1f);
    c.position = eye;
    c.tanHalfFovY = std::tan(radians(30.0f));
    return c;
}

// Blob hieu ung 1 emitter dung trong bo nho (khong can pak)
void makeEffectBlob(Vector<u8>& out, const resource::VfxEmitterData& e, const char* name) {
    resource::VfxEffectHeader h;
    h.header.type = static_cast<u16>(resource::AssetType::VfxEffect);
    h.emitterCount = 1;
    h.emittersOffset = alignUp(static_cast<u32>(sizeof(resource::VfxEffectHeader)), 16u);
    h.nameOffset = h.emittersOffset + static_cast<u32>(sizeof(resource::VfxEmitterData));
    h.nameSize = static_cast<u32>(std::strlen(name) + 1);
    h.boundsRadius = 5.0f;
    h.duration = (e.flags & resource::VfxFlag_Loop) ? 0.0f : e.delay + e.duration + e.lifeMax;
    h.header.size = alignUp(h.nameOffset + h.nameSize, 16u);
    out.clear();
    out.resize(h.header.size, 0);
    std::memcpy(out.data(), &h, sizeof(h));
    std::memcpy(out.data() + h.emittersOffset, &e, sizeof(e));
    std::memcpy(out.data() + h.nameOffset, name, std::strlen(name) + 1);
}

// Blob hieu ung nhieu node (v13) trong bo nho: emitters + nodes (+ bang curve)
void makeTreeBlob(Vector<u8>& out, Span<const resource::VfxEmitterData> es, Span<const resource::VfxNodeData> ns, Span<const f32> curves,
                  const char* name) {
    REQUIRE(es.size() == ns.size());
    resource::VfxEffectHeader h;
    h.header.type = static_cast<u16>(resource::AssetType::VfxEffect);
    h.emitterCount = static_cast<u32>(es.size());
    h.emittersOffset = alignUp(static_cast<u32>(sizeof(resource::VfxEffectHeader)), 16u);
    h.nodesOffset = alignUp(h.emittersOffset + h.emitterCount * static_cast<u32>(sizeof(resource::VfxEmitterData)), 16u);
    h.curvesOffset = alignUp(h.nodesOffset + h.emitterCount * static_cast<u32>(sizeof(resource::VfxNodeData)), 16u);
    h.curveCount = static_cast<u32>(curves.size() / resource::kVfxCurveSamples);
    h.nameOffset = alignUp(h.curvesOffset + static_cast<u32>(curves.size() * sizeof(f32)), 16u);
    h.nameSize = static_cast<u32>(std::strlen(name) + 1);
    h.boundsRadius = 10.0f;
    h.duration = 0.0f;
    h.header.size = alignUp(h.nameOffset + h.nameSize, 16u);
    out.clear();
    out.resize(h.header.size, 0);
    std::memcpy(out.data(), &h, sizeof(h));
    std::memcpy(out.data() + h.emittersOffset, es.data(), es.size() * sizeof(resource::VfxEmitterData));
    std::memcpy(out.data() + h.nodesOffset, ns.data(), ns.size() * sizeof(resource::VfxNodeData));
    if (!curves.empty()) std::memcpy(out.data() + h.curvesOffset, curves.data(), curves.size() * sizeof(f32));
    std::memcpy(out.data() + h.nameOffset, name, std::strlen(name) + 1);
}

// Emitter "tinh": khong sinh theo rate (node quyet dinh), hat dung yen, song `life` s
resource::VfxEmitterData staticEmitter(f32 life, u32 maxParticles = 256) {
    resource::VfxEmitterData e;
    e.rate = 0.0f;
    e.speedMin = e.speedMax = 0.0f;
    e.lifeMin = e.lifeMax = life;
    e.maxParticles = maxParticles;
    e.flags = 0;
    return e;
}
// Node sinh kieu Effekseer: lan dau tai offset, moi interval, count hat, toi da maxGen lan (0 = vo han)
resource::VfxNodeData genNode(f32 interval, u16 count, u32 maxGen, f32 offset = 0.0f) {
    resource::VfxNodeData n;
    n.flags = resource::VfxNode_RemoveOnLife;
    n.genIntervalMin = n.genIntervalMax = interval;
    n.genOffsetMin = n.genOffsetMax = offset;
    n.genBurstMin = n.genBurstMax = count;
    n.maxGeneration = maxGen;
    return n;
}

} // namespace

TEST_CASE("vfx: cay node kieu Effekseer (sinh theo interval, con theo cha, parentDie, trigger, dyn, kill, easing, ring, am thanh)") {
    using namespace te::resource;
    VfxSystem sys;
    VfxConfig cfg;
    cfg.seed = 11;
    REQUIRE(sys.init(cfg));
    const f32 dt = 1.0f / 60.0f;
    const renderer::SceneCamera cam = testCamera(float3(0.0f, 1.0f, 6.0f), float3(0.0f, 1.0f, 0.0f));
    SUBCASE("goc: interval 0.1 s x 3 lan x 2 hat; con: moi hat cha sinh 1 con/0.05 s, RemoveOnParent") {
        VfxEmitterData es[2] = {staticEmitter(0.5f), staticEmitter(5.0f)};
        VfxNodeData ns[2] = {genNode(0.1f, 2, 3), genNode(0.05f, 1, 0)};
        ns[1].parent = 0;
        ns[1].flags |= VfxNode_RemoveOnParent;
        Vector<u8> blob;
        makeTreeBlob(blob, Span<const VfxEmitterData>(es, 2), Span<const VfxNodeData>(ns, 2), {}, "cay");
        const EffectHandle h = sys.loadEffect(blob.span());
        REQUIRE(h.isValid());
        CHECK(sys.effectNodeCount(h) == 2);
        const VfxInstance in = sys.spawn(h, float3());
        sys.update(dt); // t = 1/60: lan 1 (2 hat goc) + moi hat goc sinh 1 con ngay (offset 0)
        CHECK(sys.stats().particles - sys.stats().children == 2);
        CHECK(sys.stats().children == 2);
        for (u32 i = 0; i < 17; ++i) sys.update(dt); // t = 0.3 s: 3 lan x 2 = 6 goc
        CHECK(sys.stats().particles - sys.stats().children == 6);
        // con: moi hat goc ~ 1 + tuoi/0.05 con; tong con > 6 x 1
        CHECK(sys.stats().children > 12);
        for (u32 i = 0; i < 30; ++i) sys.update(dt); // t = 0.8 s: goc (life 0.5) chet het -> con RemoveOnParent chet theo
        CHECK(sys.stats().particles == 0);
        CHECK_FALSE(sys.alive(in)); // het sinh (maxGen 3) + khong hat -> tu giai phong
    }
    SUBCASE("con khong RemoveOnParent song tiep; start=parentDie sinh burst dung luc cha chet") {
        VfxEmitterData es[3] = {staticEmitter(0.2f), staticEmitter(2.0f), staticEmitter(1.0f)};
        VfxNodeData ns[3] = {genNode(0.0f, 1, 1), genNode(0.0f, 1, 1), genNode(0.0f, 5, 1)};
        ns[1].parent = 0; // 1 con, giu lai sau khi cha chet
        ns[2].parent = 0;
        ns[2].startTrigger = static_cast<u8>(VfxTrigger::ParentRemoved); // 5 hat khi cha chet
        Vector<u8> blob;
        makeTreeBlob(blob, Span<const VfxEmitterData>(es, 3), Span<const VfxNodeData>(ns, 3), {}, "chet");
        const EffectHandle h = sys.loadEffect(blob.span());
        const VfxInstance in = sys.spawn(h, float3());
        sys.update(dt);
        CHECK(sys.particleCount(in) == 2); // goc + con
        for (u32 i = 0; i < 13; ++i) sys.update(dt); // t = 0.233 > 0.2: goc chet -> no 5
        CHECK(sys.particleCount(in) == 6);
        CHECK(sys.stats().children == 6);
        for (u32 i = 0; i < 60; ++i) sys.update(dt); // t = 1.23: no (life 1) chet, con (life 2) con
        CHECK(sys.particleCount(in) == 1);
        for (u32 i = 0; i < 60; ++i) sys.update(dt);
        CHECK_FALSE(sys.alive(in));
    }
    SUBCASE("trigger ngoai: start=trigger1 cho, killOn=trigger2 giet; life vo han") {
        VfxEmitterData es[1] = {staticEmitter(1.0f, 4)};
        VfxNodeData ns[1] = {genNode(0.1f, 1, 0)};
        ns[0].flags &= ~static_cast<u32>(VfxNode_RemoveOnLife);
        ns[0].startTrigger = static_cast<u8>(VfxTrigger::External1);
        ns[0].killTrigger = static_cast<u8>(VfxTrigger::External2);
        ns[0].stopTrigger = static_cast<u8>(VfxTrigger::External2);
        Vector<u8> blob;
        makeTreeBlob(blob, Span<const VfxEmitterData>(es, 1), Span<const VfxNodeData>(ns, 1), {}, "trigger");
        const EffectHandle h = sys.loadEffect(blob.span());
        const VfxInstance in = sys.spawn(h, float3());
        for (u32 i = 0; i < 30; ++i) sys.update(dt);
        CHECK(sys.particleCount(in) == 0);
        CHECK(sys.alive(in)); // dang cho trigger
        CHECK_FALSE(sys.trigger(in, 5));
        CHECK(sys.trigger(in, 1));
        for (u32 i = 0; i < 120; ++i) sys.update(dt); // 2 s: toi da 4 hat (max), khong chet (life vo han)
        CHECK(sys.particleCount(in) == 4);
        CHECK(sys.trigger(in, 2));
        sys.update(dt);
        CHECK(sys.particleCount(in) == 0);
        sys.update(dt);
        CHECK_FALSE(sys.alive(in)); // da stop + khong hat
    }
    SUBCASE("easing vi tri + kill plane: hat di tu y=2 xuong y=-2 (inQuad) chet khi qua y=0 ~ t = 0.707 life") {
        VfxEmitterData es[1] = {staticEmitter(1.0f)};
        VfxNodeData ns[1] = {genNode(0.0f, 1, 1)};
        ns[0].pos.type = static_cast<u8>(VfxParamType::Easing);
        ns[0].pos.ease = static_cast<u8>(VfxEase::InQuad);
        ns[0].pos.aMin = ns[0].pos.aMax = float3(0.0f, 2.0f, 0.0f);
        ns[0].pos.bMin = ns[0].pos.bMax = float3(0.0f, -2.0f, 0.0f);
        ns[0].killType = static_cast<u8>(VfxKillType::Plane);
        ns[0].killMin = float3(0.0f, 0.0f, 0.0f);
        Vector<u8> blob;
        makeTreeBlob(blob, Span<const VfxEmitterData>(es, 1), Span<const VfxNodeData>(ns, 1), {}, "ease");
        const EffectHandle h = sys.loadEffect(blob.span());
        const VfxInstance in = sys.spawn(h, float3());
        u32 frames = 0;
        for (; frames < 120 && (frames == 0 || sys.particleCount(in) > 0); ++frames) sys.update(dt);
        // y = 2 - 4 t^2 = 0 -> t = 0.7071 -> frame 43 (0.717 s); cho phep +-2 frame
        CHECK(frames >= 41);
        CHECK(frames <= 45);
        CHECK(sys.stats().killed == 1);
        // KillInside: cung hat nhung giet khi TREN mat phang -> chet ngay frame dau
        ns[0].flags |= VfxNode_KillInside;
        Vector<u8> blob2;
        makeTreeBlob(blob2, Span<const VfxEmitterData>(es, 1), Span<const VfxNodeData>(ns, 1), {}, "ease_in");
        const VfxInstance in2 = sys.spawn(sys.loadEffect(blob2.span()), float3());
        sys.update(dt);
        sys.update(dt);
        CHECK(sys.particleCount(in2) == 0);
    }
    SUBCASE("curve vi tri + scale PVA: hat theo bang 16 mau; scale PVA tang tuyen tinh") {
        VfxEmitterData es[1] = {staticEmitter(1.0f)};
        es[0].sizeMin = es[0].sizeMax = 1.0f;
        VfxNodeData ns[1] = {genNode(0.0f, 1, 1)};
        ns[0].pos.type = static_cast<u8>(VfxParamType::Curve);
        ns[0].pos.curve = 0;
        ns[0].killType = static_cast<u8>(VfxKillType::Plane);
        ns[0].killMin = float3(0.0f, 1.0f, 0.0f); // chet khi y < 1
        f32 curves[3 * kVfxCurveSamples];
        for (u32 i = 0; i < kVfxCurveSamples; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kVfxCurveSamples - 1);
            curves[i] = 0.0f;                   // x
            curves[kVfxCurveSamples + i] = 2.0f - 2.0f * t; // y: 2 -> 0 tuyen tinh -> qua y = 1 tai t = 0.5
            curves[2 * kVfxCurveSamples + i] = 0.0f;
        }
        Vector<u8> blob;
        makeTreeBlob(blob, Span<const VfxEmitterData>(es, 1), Span<const VfxNodeData>(ns, 1), Span<const f32>(curves, 3 * kVfxCurveSamples), "curve");
        const EffectHandle h = sys.loadEffect(blob.span());
        const VfxInstance in = sys.spawn(h, float3());
        u32 frames = 0;
        for (; frames < 120 && (frames == 0 || sys.particleCount(in) > 0); ++frames) sys.update(dt);
        CHECK(frames >= 29);
        CHECK(frames <= 33);
    }
    SUBCASE("tham so dong: dyn life x2, scale theo param, alpha") {
        VfxEmitterData es[1] = {staticEmitter(0.5f)};
        VfxNodeData ns[1] = {genNode(0.0f, 1, 1)};
        ns[0].dynBind[0] = static_cast<u8>((static_cast<u8>(VfxDynTarget::Life) << 4) | 1u); // life *= param 0
        Vector<u8> blob;
        makeTreeBlob(blob, Span<const VfxEmitterData>(es, 1), Span<const VfxNodeData>(ns, 1), {}, "dyn");
        const EffectHandle h = sys.loadEffect(blob.span());
        const VfxInstance a = sys.spawn(h, float3());
        const VfxInstance b = sys.spawn(h, float3(1.0f, 0.0f, 0.0f));
        CHECK(sys.setParam(b, 0, 2.0f));
        CHECK(sys.param(b, 0) == 2.0f);
        CHECK_FALSE(sys.setParam(b, 4, 1.0f));
        for (u32 i = 0; i < 45; ++i) sys.update(dt); // 0.75 s: a (0.5 s) chet, b (1 s) con
        CHECK_FALSE(sys.alive(a));
        CHECK(sys.particleCount(b) == 1);
        for (u32 i = 0; i < 30; ++i) sys.update(dt);
        CHECK_FALSE(sys.alive(b));
    }
    SUBCASE("ring: moi hat = 2 quad x segments; billboard fixed + NoDepth tach batch") {
        VfxEmitterData es[2] = {staticEmitter(1.0f), staticEmitter(1.0f)};
        es[0].renderMode = static_cast<u8>(VfxRenderMode::Ring);
        es[0].sizeMin = es[0].sizeMax = 2.0f;
        VfxNodeData ns[2] = {genNode(0.0f, 3, 1), genNode(0.0f, 2, 1)};
        ns[0].ringSegments = 12;
        ns[0].ringInner = 0.5f;
        ns[1].billboard = static_cast<u8>(VfxBillboard::Fixed);
        ns[1].flags |= VfxNode_NoDepth;
        Vector<u8> blob;
        makeTreeBlob(blob, Span<const VfxEmitterData>(es, 2), Span<const VfxNodeData>(ns, 2), {}, "ring");
        const EffectHandle h = sys.loadEffect(blob.span());
        const VfxInstance in = sys.spawn(h, float3(0.0f, 1.0f, 0.0f));
        sys.update(dt, cam, 256, 256);
        CHECK(sys.particleCount(in) == 5);
        CHECK(sys.stats().quads == 3u * 12u * 2u + 2u);
        CHECK(sys.stats().particlesDrawn == 5);
        sys.stopAll(true);
    }
    SUBCASE("am thanh: callback moi hat (hoac 1 lan voi SoundOnce), khong phat khi prewarm") {
        struct Count {
            u32 n = 0;
            AssetId last = kInvalidAssetId;
            f32 vol = 0.0f;
        } count;
        sys.setSoundCallback(
            [](const VfxSoundEvent& e, void* user) {
                Count* c = static_cast<Count*>(user);
                ++c->n;
                c->last = e.clip;
                c->vol = e.volume;
            },
            &count);
        VfxEmitterData es[1] = {staticEmitter(0.2f)};
        VfxNodeData ns[1] = {genNode(0.0f, 3, 1)};
        ns[0].sound = makeAssetId("audio/no");
        ns[0].soundVolumeMin = ns[0].soundVolumeMax = 0.5f;
        Vector<u8> blob;
        makeTreeBlob(blob, Span<const VfxEmitterData>(es, 1), Span<const VfxNodeData>(ns, 1), {}, "sound");
        const VfxInstance in = sys.spawn(sys.loadEffect(blob.span()), float3());
        sys.update(dt);
        CHECK(count.n == 3);
        CHECK(count.last == makeAssetId("audio/no"));
        CHECK(count.vol == 0.5f);
        CHECK(sys.stats().soundEvents == 3);
        sys.stop(in, true);
        ns[0].flags |= VfxNode_SoundOnce;
        Vector<u8> blob2;
        makeTreeBlob(blob2, Span<const VfxEmitterData>(es, 1), Span<const VfxNodeData>(ns, 1), {}, "sound1");
        sys.spawn(sys.loadEffect(blob2.span()), float3());
        sys.update(dt);
        CHECK(count.n == 4);
        sys.stopAll(true);
    }
    SUBCASE("lodMask: node chi tier mid/high khong sinh o Low; aim + bind NotBind") {
        VfxEmitterData es[2] = {staticEmitter(1.0f), staticEmitter(1.0f)};
        VfxNodeData ns[2] = {genNode(0.0f, 2, 1), genNode(0.0f, 2, 1)};
        ns[1].lodMask = 6; // mid + high
        ns[0].flags |= VfxNode_Aim;
        ns[0].bindPos = static_cast<u8>(VfxBind::NotBind);
        Vector<u8> blob;
        makeTreeBlob(blob, Span<const VfxEmitterData>(es, 2), Span<const VfxNodeData>(ns, 2), {}, "lod");
        const EffectHandle h = sys.loadEffect(blob.span());
        sys.setQualityTier(0);
        const VfxInstance lo = sys.spawn(h, float3());
        CHECK(sys.setTarget(lo, float3(3.0f, 4.0f, 0.0f)));
        sys.update(dt);
        CHECK(sys.particleCount(lo) == 2);
        CHECK(sys.param(lo, 3) == doctest::Approx(5.0f)); // Aim: param 3 = khoang cach toi muc tieu
        CHECK(sys.clearTarget(lo));
        sys.setQualityTier(2);
        const VfxInstance hi = sys.spawn(h, float3());
        sys.update(dt);
        CHECK(sys.particleCount(hi) == 4);
        sys.stopAll(true);
    }
    sys.shutdown();
}

TEST_CASE("vfx: asset cay node tu ground.pak (fixture tree.xml: nested, curve, force, kill)") {
    using namespace te::resource;
    char path[512];
    if (!groundPak(path, sizeof(path))) return;
    ResourceSystem res;
    REQUIRE(res.init(ResourceConfig{}));
    REQUIRE(res.mountPak(path) >= 0);
    Vector<u8> blob;
    REQUIRE(res.loadBlob("vfx/tree", blob, AssetType::VfxEffect));
    const VfxEffectView v = VfxEffectView::parse(blob.span());
    REQUIRE(v.valid());
    REQUIRE(v.hasNodes());
    REQUIRE(v.header->emitterCount == 6);
    const Span<const VfxNodeData> ns = v.nodes();
    REQUIRE(ns.size() == 6);
    CHECK(v.curveCount() == 3); // smoke posCurve (x, y, z)
    // shock(0) > sparks(1); bolt(2) > impact(3); beam(4); smoke(5)
    CHECK(ns[0].parent == kVfxNoParent);
    CHECK(ns[1].parent == 0);
    CHECK(ns[3].parent == 2);
    CHECK(ns[4].parent == kVfxNoParent);
    CHECK((ns[0].flags & VfxNode_LegacyRate) == 0);
    CHECK(ns[0].scale.type == static_cast<u8>(VfxParamType::Easing));
    CHECK(ns[0].scale.ease == static_cast<u8>(VfxEase::OutCubic));
    CHECK(ns[0].ringSegments == 16);
    CHECK(ns[0].billboard == static_cast<u8>(VfxBillboard::Fixed));
    CHECK(v.emitters()[0].renderMode == static_cast<u8>(VfxRenderMode::Ring));
    CHECK(ns[1].genBurstMin == 3);
    CHECK(ns[1].genBurstMax == 5);
    CHECK(ns[1].maxGeneration == 6);
    CHECK(ns[1].killType == static_cast<u8>(VfxKillType::Plane));
    CHECK(ns[1].bindPos == static_cast<u8>(VfxBind::WhenCreating));
    CHECK(ns[2].pos.type == static_cast<u8>(VfxParamType::Easing));
    CHECK(ns[2].pos.bMax.z == 4.0f);
    CHECK(ns[3].startTrigger == static_cast<u8>(VfxTrigger::ParentRemoved));
    CHECK(ns[4].startTrigger == static_cast<u8>(VfxTrigger::External1));
    CHECK(ns[4].killTrigger == static_cast<u8>(VfxTrigger::External2));
    CHECK((ns[4].flags & VfxNode_RemoveOnLife) == 0);
    CHECK((ns[4].flags & VfxNode_Aim) != 0);
    CHECK(ns[4].dynBind[0] == ((static_cast<u8>(VfxDynTarget::Length) << 4) | 4u));
    CHECK(ns[4].pivot.y == -0.5f);
    CHECK(ns[5].lodMask == 6);
    CHECK(ns[5].pos.type == static_cast<u8>(VfxParamType::Curve));
    CHECK(ns[5].pos.curve == 0);
    CHECK(ns[5].force[0].type == static_cast<u8>(VfxForceType::Turbulence));
    CHECK(ns[5].force[1].type == static_cast<u8>(VfxForceType::Drag));
    CHECK((ns[5].flags & VfxNode_LegacyRate) != 0);
    const f32* cy = v.curve(1);
    REQUIRE(cy != nullptr);
    CHECK(cy[0] == 0.0f);
    CHECK(cy[kVfxCurveSamples - 1] == doctest::Approx(2.0f));
    // sim: ring 1 hat + tia lua, dan + no khi cha chet, beam cho trigger
    VfxSystem sys;
    VfxConfig cfg;
    cfg.seed = 3;
    cfg.qualityTier = 2;
    REQUIRE(sys.init(cfg));
    const EffectHandle h = sys.loadEffect(blob.span(), makeAssetId("vfx/tree"));
    REQUIRE(h.isValid());
    CHECK(sys.effectNodeCount(h) == 6);
    const f32 dt = 1.0f / 60.0f;
    const renderer::SceneCamera cam = testCamera(float3(0.0f, 2.0f, 8.0f), float3(0.0f, 1.0f, 0.0f));
    const VfxInstance in = sys.spawn(h, float3());
    sys.update(dt, cam, 256, 256);
    const VfxStats& st = sys.stats();
    CHECK(st.children >= 3);                 // sparks dot dau (3..5)
    CHECK(st.quads >= 16u * 2u + 3u + 1u);   // ring 16 doan x 2 + sparks + bolt
    for (u32 i = 0; i < 40; ++i) sys.update(dt, cam, 256, 256); // 0.68 s: shock chet, bolt (0.5 s) chet -> impact 8 hat
    CHECK(st.particles > 0);
    CHECK(st.children >= 8);
    CHECK(sys.trigger(in, 1));
    sys.update(dt, cam, 256, 256);
    CHECK(st.emitters == 6);
    sys.stop(in);
    for (u32 i = 0; i < 200; ++i) sys.update(dt, cam, 256, 256);
    CHECK_FALSE(sys.alive(in));
    sys.shutdown();
    res.shutdown();
}

TEST_CASE("vfx: asset VfxEffect tu ground.pak (fixture cooker --vfx)") {
    char path[512];
    if (!groundPak(path, sizeof(path))) return;
    resource::ResourceSystem res;
    REQUIRE(res.init(resource::ResourceConfig{}));
    REQUIRE(res.mountPak(path) >= 0);
    Vector<u8> blob;
    REQUIRE(res.loadBlob("vfx/test", blob, resource::AssetType::VfxEffect));
    const resource::VfxEffectView v = resource::VfxEffectView::parse(blob.span());
    REQUIRE(v.valid());
    CHECK(std::strcmp(v.name(), "test") == 0);
    REQUIRE(v.header->emitterCount == 5);
    CHECK(v.header->duration == 0.0f); // co emitter lap
    const Span<const resource::VfxEmitterData> em = v.emitters();
    CHECK(em[0].burstCount == 20);
    CHECK(em[0].rate == 0.0f);
    CHECK(em[0].lifeMin == 1.0f);
    CHECK(em[0].gravity.y == doctest::Approx(-9.8f));
    CHECK((em[0].flags & resource::VfxFlag_Loop) == 0);
    CHECK(em[0].shape == static_cast<u8>(resource::VfxShape::Sphere));
    CHECK(em[0].colorLut[0] == 0xFF0000FFu); // #FF0000FF -> R byte thap
    CHECK((em[0].colorLut[7] >> 24) == 0u);  // alpha cuoi 0
    CHECK(em[0].texture != resource::kInvalidAssetId);
    CHECK(res.hasAsset(resource::makeAssetId("vfx/dot")));
    CHECK(em[1].blend == static_cast<u8>(resource::VfxBlend::Alpha));
    CHECK(em[1].priority == 40);
    CHECK(em[1].texture == resource::kInvalidAssetId);
    CHECK(em[2].renderMode == static_cast<u8>(resource::VfxRenderMode::Stretched));
    CHECK(em[2].direction.x == 1.0f);
    CHECK(em[3].renderMode == static_cast<u8>(resource::VfxRenderMode::Trail));
    CHECK(em[4].renderMode == static_cast<u8>(resource::VfxRenderMode::Mesh));
    REQUIRE(em[4].mesh != resource::kInvalidAssetId);
    Vector<u8> mesh;
    REQUIRE(res.loadBlob(em[4].mesh, mesh, resource::AssetType::Mesh));
    const resource::MeshView mv = resource::MeshView::parse(mesh.span());
    REQUIRE(mv.valid());
    CHECK(mv.header->vertexCount == 4);
    CHECK(mv.header->lods[0].indexCount == 6);
    // VfxSystem nap theo ten
    VfxSystem sys;
    REQUIRE(sys.init(nullptr, &res, VfxConfig{}));
    const EffectHandle h = sys.loadEffectAsset("vfx/test");
    REQUIRE(h.isValid());
    CHECK(sys.effectEmitterCount(h) == 5);
    CHECK(std::strcmp(sys.effectName(h), "test") == 0);
    CHECK(sys.loadEffectAsset("vfx/test").value == h.value); // lan 2 tra handle cu
    CHECK_FALSE(sys.loadEffectAsset("vfx/khong_co").isValid());
    sys.shutdown();
    res.shutdown();
}

TEST_CASE("vfx: sim headless xac dinh (burst, rate, doi song, stop, tu giai phong)") {
    char path[512];
    if (!groundPak(path, sizeof(path))) return;
    resource::ResourceSystem res;
    REQUIRE(res.init(resource::ResourceConfig{}));
    REQUIRE(res.mountPak(path) >= 0);
    VfxSystem sys;
    VfxConfig cfg;
    cfg.seed = 7;
    REQUIRE(sys.init(cfg));
    Vector<u8> blob;
    REQUIRE(res.loadBlob("vfx/test", blob, resource::AssetType::VfxEffect));
    const EffectHandle h = sys.loadEffect(blob.span(), resource::makeAssetId("vfx/test"));
    REQUIRE(h.isValid());
    const f32 dt = 1.0f / 60.0f;
    SUBCASE("burst 20 ngay frame dau, chet sau 1 s; rate 30/s x 0.5 s ~ 15 hat") {
        const VfxInstance in = sys.spawn(h, float3(0.0f, 0.0f, 0.0f));
        REQUIRE(in.isValid());
        CHECK(sys.alive(in));
        sys.update(dt);
        // burst 20 (emitter 0) + mesh burst 2 (emitter 4); steady/streak/trail chua tich du 1 hat
        CHECK(sys.particleCount(in) >= 22);
        CHECK(sys.particleCount(in) <= 24);
        for (u32 i = 0; i < 59; ++i) sys.update(dt);
        // t = 1.0 s: burst (life 1 s) da chet; steady 30/s x 0.5 s = 15 +- 1; streak 10/s x 0.5 = 5; trail 8 x 0.6 ~ 5; mesh 2
        const u32 n = sys.particleCount(in);
        CHECK(n >= 22);
        CHECK(n <= 32);
        CHECK(sys.stats().particles == n);
        CHECK(sys.stats().instances == 1);
        CHECK(sys.stats().emitters == 5);
        // stop: ngung sinh, het doi song (1 s) -> instance tu giai phong
        CHECK(sys.stop(in));
        for (u32 i = 0; i < 80; ++i) sys.update(dt);
        CHECK_FALSE(sys.alive(in));
        CHECK(sys.stats().instances == 0);
        CHECK(sys.stats().particles == 0);
    }
    SUBCASE("stop ngay + handle cu khong hop le sau khi dung lai slot") {
        const VfxInstance a = sys.spawn(h, float3(1.0f, 0.0f, 0.0f));
        REQUIRE(sys.stop(a, true));
        CHECK_FALSE(sys.alive(a));
        const VfxInstance b = sys.spawn(h, float3(2.0f, 0.0f, 0.0f));
        CHECK(b.isValid());
        CHECK(b.value != a.value); // generation khac
        CHECK_FALSE(sys.alive(a));
        CHECK(sys.alive(b));
        CHECK(sys.setTransform(b, float3(3.0f, 1.0f, 0.0f), 0.5f));
        CHECK(sys.position(b).x == 3.0f);
        CHECK_FALSE(sys.setTransform(a, float3(), 0.0f));
        sys.stopAll(true);
        CHECK(sys.stats().instances == 0);
    }
    SUBCASE("hieu ung mot lan (khong loop) tu het; prewarm; cung seed -> cung ket qua") {
        resource::VfxEmitterData e;
        e.rate = 0.0f;
        e.burstCount = 5;
        e.duration = 0.2f;
        e.lifeMin = e.lifeMax = 0.3f;
        e.flags = 0; // khong loop
        Vector<u8> one;
        makeEffectBlob(one, e, "motlan");
        const EffectHandle h1 = sys.loadEffect(one.span());
        REQUIRE(h1.isValid());
        const VfxInstance in = sys.spawn(h1, float3());
        sys.update(dt);
        CHECK(sys.particleCount(in) == 5);
        for (u32 i = 0; i < 40; ++i) sys.update(dt); // 0.68 s > delay + duration + life
        CHECK_FALSE(sys.alive(in));
        // prewarm: emitter lap rate 20, life 1 -> ngay sau spawn da co ~20 hat
        resource::VfxEmitterData p;
        p.rate = 20.0f;
        p.duration = 1.0f;
        p.lifeMin = p.lifeMax = 1.0f;
        p.flags = resource::VfxFlag_Loop | resource::VfxFlag_Prewarm;
        Vector<u8> pre;
        makeEffectBlob(pre, p, "prewarm");
        const EffectHandle h2 = sys.loadEffect(pre.span());
        const VfxInstance ip = sys.spawn(h2, float3());
        CHECK(sys.particleCount(ip) >= 18);
        CHECK(sys.particleCount(ip) <= 21);
        sys.stop(ip, true);
        // cung seed: 2 he thong cho cung so hat moi frame
        VfxSystem s2;
        REQUIRE(s2.init(cfg));
        VfxSystem s3;
        REQUIRE(s3.init(cfg));
        const EffectHandle e2 = s2.loadEffect(blob.span()), e3 = s3.loadEffect(blob.span());
        const VfxInstance i2 = s2.spawn(e2, float3()), i3 = s3.spawn(e3, float3());
        bool same = true;
        for (u32 i = 0; i < 90; ++i) {
            s2.update(dt);
            s3.update(dt);
            same = same && s2.particleCount(i2) == s3.particleCount(i3);
        }
        CHECK(same);
        s2.shutdown();
        s3.shutdown();
    }
    sys.shutdown();
    res.shutdown();
}

TEST_CASE("vfx: ngan sach fill -> throttle + tat emitter uu tien thap; cull ngoai frustum") {
    VfxSystem sys;
    VfxConfig cfg;
    cfg.fillBudgetScreens = 1.0f;
    REQUIRE(sys.init(cfg));
    // hat rat to ngay truoc camera: moi hat phu ca man hinh
    resource::VfxEmitterData big;
    big.rate = 60.0f;
    big.lifeMin = big.lifeMax = 1.0f;
    big.sizeMin = big.sizeMax = 20.0f;
    big.speedMin = big.speedMax = 0.0f;
    big.priority = 40; // thap -> bi tat khi vuot 1.5x
    big.flags = resource::VfxFlag_Loop;
    Vector<u8> blob;
    makeEffectBlob(blob, big, "to");
    const EffectHandle h = sys.loadEffect(blob.span());
    REQUIRE(h.isValid());
    const renderer::SceneCamera cam = testCamera(float3(0.0f, 0.0f, 4.0f), float3(0.0f, 0.0f, 0.0f));
    const VfxInstance in = sys.spawn(h, float3(0.0f, 0.0f, 0.0f));
    REQUIRE(in.isValid());
    const f32 dt = 1.0f / 60.0f;
    for (u32 i = 0; i < 30; ++i) sys.update(dt, cam, 256, 256);
    const VfxStats& st = sys.stats();
    CHECK(st.fillScreens > 1.5f); // 30 hat x 1 man hinh
    CHECK(st.throttle < 0.7f); // can bang quanh budget/fill
    CHECK(st.throttledEmitters == 1);
    CHECK(st.particlesDrawn == st.particles);
    CHECK(st.quads == st.particles);
    CHECK(st.culled == 0);
    // instance sau lung camera (uu tien cao -> van sinh): cull, van sim, khong ve
    big.priority = 200;
    Vector<u8> blobHi;
    makeEffectBlob(blobHi, big, "to_uutien");
    const EffectHandle hHi = sys.loadEffect(blobHi.span());
    const VfxInstance behind = sys.spawn(hHi, float3(0.0f, 0.0f, 40.0f));
    sys.update(dt, cam, 256, 256);
    sys.update(dt, cam, 256, 256);
    CHECK(st.culled == 1);
    CHECK(st.instances == 2);
    CHECK(sys.particleCount(behind) > 0);
    CHECK(st.particlesDrawn < st.particles);
    // tat het -> fill ve 0, throttle hoi lai dan
    sys.stopAll(true);
    for (u32 i = 0; i < 40; ++i) sys.update(dt, cam, 256, 256);
    CHECK(st.fillScreens == 0.0f);
    CHECK(st.throttle > 0.95f);
    sys.shutdown();
}

TEST_CASE("vfx: ve offscreen Vulkan (overlay full-res co depth + half-res composite)") {
    using namespace rhi;
    char path[512];
    if (!groundPak(path, sizeof(path))) return;
    DeviceDesc dd;
    dd.backend = Backend::Vulkan;
    dd.width = dd.height = 256;
    if (!isBackendCompiled(Backend::Vulkan)) {
        MESSAGE("bo qua: khong co backend Vulkan");
        return;
    }
    Device* dev = createDevice(dd);
    if (!dev) {
        MESSAGE("bo qua: khong tao duoc device Vulkan headless");
        return;
    }
    {
        resource::ResourceSystem res;
        REQUIRE(res.init(resource::ResourceConfig{}));
        REQUIRE(res.mountPak(path) >= 0);
        VfxSystem sys;
        VfxConfig cfg;
        cfg.seed = 3;
        REQUIRE(sys.init(dev, &res, cfg));
        TextureDesc td;
        td.format = dev->caps().swapchainFormat;
        if (td.format == Format::Undefined) td.format = Format::BGRA8_UNORM;
        td.width = td.height = 256;
        td.usage = TextureUsage::RenderTarget | TextureUsage::TransferSrc;
        const TextureHandle color = dev->createTexture(td);
        td.format = Format::D32_FLOAT;
        td.usage = TextureUsage::DepthStencil | TextureUsage::Sampled; // half-res doc depth
        const TextureHandle depth = dev->createTexture(td);
        REQUIRE(color.isValid());
        REQUIRE(depth.isValid());
        // hieu ung sang: burst 40 hat trang additive dung yen truoc camera
        resource::VfxEmitterData e;
        e.rate = 0.0f;
        e.burstCount = 40;
        e.duration = 1.0f;
        e.lifeMin = e.lifeMax = 5.0f;
        e.sizeMin = e.sizeMax = 0.6f;
        e.speedMin = e.speedMax = 0.0f;
        e.shape = static_cast<u8>(resource::VfxShape::Sphere);
        e.shapeRadius = 0.8f;
        e.flags = resource::VfxFlag_Loop;
        e.texture = resource::makeAssetId("vfx/dot");
        Vector<u8> blob;
        makeEffectBlob(blob, e, "sang");
        const EffectHandle h = sys.loadEffect(blob.span());
        REQUIRE(h.isValid());
        const renderer::SceneCamera cam = testCamera(float3(0.0f, 0.0f, 4.0f), float3(0.0f, 0.0f, 0.0f));
        const VfxInstance in = sys.spawn(h, float3());
        REQUIRE(in.isValid());
        auto clearPass = [&](CommandList* cmd, bool storeDepth, const renderer::SceneRenderTarget& rt) {
            ColorAttachment ca;
            ca.texture = color;
            ca.load = LoadOp::Clear;
            ca.clear.color[0] = ca.clear.color[1] = ca.clear.color[2] = 0.0f;
            ca.clear.color[3] = 1.0f;
            RenderPassDesc rp;
            rp.colors = Span<const ColorAttachment>(&ca, 1);
            rp.depth.texture = depth;
            rp.depth.load = LoadOp::Clear;
            rp.depth.store = storeDepth ? StoreOp::Store : StoreOp::DontCare;
            rp.depth.clear.depth = 0.0f;
            rp.width = rp.height = 256;
            cmd->beginRenderPass(rp);
            if (rt.overlay) rt.overlay(cmd, rt.overlayUser); // nhu SceneRenderer goi overlay trong pass chinh
            cmd->endRenderPass();
        };
        auto countLit = [&](u32& lit, u32& center) {
            Vector<u8> px(systemAllocator(), MemTag::Vfx);
            u32 w = 0, hh = 0;
            REQUIRE(dev->readbackTexture(color, px, w, hh));
            REQUIRE(w == 256);
            lit = center = 0;
            for (u32 y = 0; y < 256; ++y) {
                for (u32 x = 0; x < 256; ++x) {
                    const u8* p = &px[(static_cast<usize>(y) * w + x) * 4];
                    const bool on = p[0] > 30 || p[1] > 30 || p[2] > 30;
                    lit += on ? 1u : 0u;
                    if (on && x > 96 && x < 160 && y > 96 && y < 160) ++center;
                }
            }
        };
        // --- full-res: overlay trong pass co depth ---
        sys.update(1.0f / 60.0f, cam, 256, 256);
        CHECK(sys.stats().particles == 40);
        CHECK(sys.stats().quads == 40);
        REQUIRE(dev->beginFrame());
        renderer::SceneRenderTarget rt;
        rt.color = color;
        rt.depth = depth;
        rt.width = rt.height = 256;
        rt.preRotation = float4x4::identity();
        sys.prepare(rt);
        CHECK(rt.overlay != nullptr);
        CHECK_FALSE(rt.storeDepth);
        {
            CommandList* cmd = dev->beginCommandList();
            clearPass(cmd, false, rt);
            CommandList* lists[] = {cmd};
            dev->submit(Span<CommandList* const>(lists, 1));
        }
        sys.render(rt); // full-res: khong lam gi
        CHECK(sys.stats().draws == 1); // 1 batch (1 texture)
        u32 lit = 0, center = 0;
        countLit(lit, center);
        CHECK(lit > 1500);
        CHECK(center > 500);
        dev->endFrame();
        // --- half-res: giu depth, pass 1/2 + ghep ---
        sys.setHalfRes(1);
        CHECK(sys.wantsSampledDepth());
        sys.update(1.0f / 60.0f, cam, 256, 256);
        REQUIRE(dev->beginFrame());
        renderer::SceneRenderTarget rt2;
        rt2.color = color;
        rt2.depth = depth;
        rt2.width = rt2.height = 256;
        rt2.preRotation = float4x4::identity();
        sys.prepare(rt2);
        CHECK(rt2.overlay == nullptr);
        CHECK(rt2.storeDepth);
        CHECK(sys.halfResActive());
        {
            CommandList* cmd = dev->beginCommandList();
            clearPass(cmd, true, rt2);
            CommandList* lists[] = {cmd};
            dev->submit(Span<CommandList* const>(lists, 1));
        }
        sys.render(rt2);
        CHECK(sys.stats().draws == 2); // hat + ghep
        CHECK(sys.stats().halfResW == 128);
        u32 lit2 = 0, center2 = 0;
        countLit(lit2, center2);
        CHECK(lit2 > 1500);
        CHECK(center2 > 500);
        dev->endFrame();
        // --- trail: instance di chuyen moi frame (nhu script move), dai phai ve ra pixel ---
        sys.setHalfRes(0);
        sys.stopAll(true);
        resource::VfxEmitterData et;
        et.renderMode = static_cast<u8>(resource::VfxRenderMode::Trail);
        et.rate = 30.0f;
        et.duration = 1.0f;
        et.lifeMin = et.lifeMax = 1.0f;
        et.sizeMin = et.sizeMax = 0.3f;
        et.speedMin = 0.2f;
        et.speedMax = 0.4f;
        et.shape = static_cast<u8>(resource::VfxShape::Sphere);
        et.shapeRadius = 0.2f;
        et.flags = resource::VfxFlag_Loop | resource::VfxFlag_InheritVelocity;
        et.inheritVelocity = 0.3f;
        et.trailLife = 0.5f;
        et.trailMinDist = 0.02f;
        et.texture = resource::makeAssetId("vfx/dot");
        makeEffectBlob(blob, et, "duoi");
        const EffectHandle ht = sys.loadEffect(blob.span());
        REQUIRE(ht.isValid());
        const VfxInstance it = sys.spawn(ht, float3(-1.0f, 0.0f, 0.0f));
        REQUIRE(it.isValid());
        for (u32 f = 0; f < 30; ++f) {
            sys.setTransform(it, float3(-1.0f + static_cast<f32>(f) * 0.06f, 0.0f, 0.0f), 0.0f);
            sys.update(1.0f / 60.0f, cam, 256, 256);
        }
        CHECK(sys.stats().particles > 5);
        CHECK(sys.stats().quads > sys.stats().particles); // moi hat >= 1 doan dai
        REQUIRE(dev->beginFrame());
        renderer::SceneRenderTarget rt3;
        rt3.color = color;
        rt3.depth = depth;
        rt3.width = rt3.height = 256;
        rt3.preRotation = float4x4::identity();
        sys.prepare(rt3);
        {
            CommandList* cmd = dev->beginCommandList();
            clearPass(cmd, false, rt3);
            CommandList* lists[] = {cmd};
            dev->submit(Span<CommandList* const>(lists, 1));
        }
        sys.render(rt3);
        u32 lit3 = 0, center3 = 0;
        countLit(lit3, center3);
        MESSAGE("trail: ", sys.stats().particles, " hat, ", sys.stats().quads, " quad, ", lit3, " pixel sang");
        CHECK(lit3 > 300);
        dev->endFrame();
        dev->waitIdle();
        sys.shutdown();
        dev->destroyTexture(color);
        dev->destroyTexture(depth);
        res.shutdown();
    }
    destroyDevice(dev);
}
