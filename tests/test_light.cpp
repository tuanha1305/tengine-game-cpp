// Bake anh sang (roadmap 54): asset LightBake tu pak (fixture cooker ground.glb: dat 40 m y=0, san y=1, mai 10x10 y=5
// tai x,z in [-15,-5]): bong tinh duoi mai, probe SH (sky visibility duoi mai < ngoai troi); SceneRenderer ve offscreen
// Vulkan: dat duoi mai toi hon khi bat bong tinh (bake) hoac CSM (caster tinh), sang lai khi tat.
#include <te/core/cvar.h>
#include <te/platform/platform.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/asset_views.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>

#include <doctest/doctest.h>

#include <cmath>
#include <cstdio>

using namespace te;
using namespace te::resource;

namespace {

bool groundPak(char* path, usize n) {
    std::snprintf(path, n, "%s/cooked_test/ground_spawns/ground.pak", TE_TEST_BINARY_DIR);
    if (!platform::fileExists(path)) {
        MESSAGE("bo qua: chua co ", path, " (chay ctest te_cooker_ground_spawns truoc)");
        return false;
    }
    return true;
}

} // namespace

TEST_CASE("light: asset LightBake cua ground.glb (bong tinh + probe SH)") {
    char path[512];
    if (!groundPak(path, sizeof(path))) return;
    ResourceSystem res;
    REQUIRE(res.init(ResourceConfig{}));
    REQUIRE(res.mountPak(path) >= 0);
    Vector<u8> blob;
    REQUIRE(res.loadBlob(makeAssetId("light/ground"), blob, AssetType::LightBake));
    const LightBakeView lv = LightBakeView::parse(blob.span());
    REQUIRE(lv.valid());
    const LightBakeHeader& h = *lv.header;
    CHECK(h.header.version == kAssetVersion);
    CHECK(lv.hasShadow());
    CHECK(h.texelSize == doctest::Approx(0.5f));
    CHECK(h.shadowWidth >= 80);
    CHECK(h.shadowHeight >= 80);
    CHECK(h.gridX == 5); // 40 m / 8 m
    CHECK(h.gridZ == 5);
    CHECK(h.probeCount == 25);
    CHECK(std::fabs(length(h.sunDir) - 1.0f) < 1e-3f);
    // scene tham chieu light bake
    Vector<u8> sceneBlob;
    REQUIRE(res.loadBlob(makeAssetId("scenes/ground"), sceneBlob, AssetType::Scene));
    const SceneView sv = SceneView::parse(sceneBlob.span());
    REQUIRE(sv.valid());
    CHECK(sv.header->lightBake == makeAssetId("light/ground"));

    // bong tinh: diem duoi mai (mai 10x10 y=5 tai [-15,-5]; mat troi (0.4,1,0.3) -> tia len cham mai) toi, ngoai troi sang
    CHECK(lv.sunVisibility(float3(-10.0f, 0.05f, -10.0f)) == 0.0f);
    CHECK(lv.sunVisibility(float3(10.0f, 0.05f, -10.0f)) == 1.0f);
    CHECK(lv.sunVisibility(float3(-10.0f, 0.05f, 12.0f)) == 1.0f);
    // mat tren mai van sang
    CHECK(lv.sunVisibility(float3(-10.0f, 5.05f, -10.0f)) == 1.0f);

    // probe: duoi mai sky visibility thap, ngoai troi ~1; moi probe deu co dat (dat 40 m phu het luoi)
    u32 valid = 0;
    for (const LightProbe& lp : lv.probes()) valid += lp.skyVisibility >= 0.0f ? 1u : 0u;
    CHECK(valid == 25);
    const LightProbe* under = lv.nearestProbe(float3(-8.0f, 1.0f, -8.0f));
    const LightProbe* open = lv.nearestProbe(float3(16.0f, 1.0f, 16.0f));
    REQUIRE(under != nullptr);
    REQUIRE(open != nullptr);
    CHECK(under->skyVisibility < 0.75f); // mai 10x10 cach 3,8 m che ~1/3 nua cau
    CHECK(open->skyVisibility > 0.9f);
    CHECK(under->position.y == doctest::Approx(h.probeHeight).epsilon(0.05));
    // SH: probe thoang -> ambient huong len ~ 1 (troi radiance 1), huong xuong ~ bounce dat; duoi mai len < thoang len
    const float3 openUp = LightBakeView::evalSh(open->sh, float3(0.0f, 1.0f, 0.0f));
    const float3 openDown = LightBakeView::evalSh(open->sh, float3(0.0f, -1.0f, 0.0f));
    const float3 underUp = LightBakeView::evalSh(under->sh, float3(0.0f, 1.0f, 0.0f));
    MESSAGE("probe thoang sky ", open->skyVisibility, " sh0 ", open->sh[0], " sh3 ", open->sh[3], " | duoi mai sky ", under->skyVisibility,
            " sh0 ", under->sh[0], " sh3 ", under->sh[3], " pos ", under->position.x, ",", under->position.y, ",", under->position.z);
    CHECK(openUp.y > 0.75f);
    CHECK(openUp.y < 1.3f);
    CHECK(openDown.y < openUp.y);
    CHECK(underUp.y < openUp.y * 0.8f);
    // noi suy
    f32 sh[12];
    f32 sky = 0.0f;
    CHECK(lv.sample(float3(-8.0f, 1.0f, -8.0f), sh, sky));
    CHECK(sky == doctest::Approx(under->skyVisibility).epsilon(0.01));
    CHECK(lv.sample(float3(0.0f, 1.0f, 0.0f), sh, sky)); // giua 4 probe
}

TEST_CASE("light: SceneRenderer ve offscreen Vulkan: bong tinh (bake) va CSM lam dat duoi mai toi") {
    using namespace rhi;
    char path[512];
    if (!groundPak(path, sizeof(path))) return;
    if (!isBackendCompiled(Backend::Vulkan)) {
        MESSAGE("bo qua: khong co backend Vulkan");
        return;
    }
    DeviceDesc dd;
    dd.backend = Backend::Vulkan;
    dd.width = dd.height = 256;
    Device* dev = createDevice(dd);
    if (!dev) {
        MESSAGE("bo qua: khong tao duoc device Vulkan headless");
        return;
    }
    CVar* cvShadow = CVarRegistry::find("r.shadow");
    CVar* cvStatic = CVarRegistry::find("r.shadowStatic");
    CVar* cvProbes = CVarRegistry::find("r.probes");
    REQUIRE(cvShadow != nullptr);
    REQUIRE(cvStatic != nullptr);
    REQUIRE(cvProbes != nullptr);
    const i32 shadow0 = cvShadow->asInt();
    const bool static0 = cvStatic->asBool(), probes0 = cvProbes->asBool();
    // Do do sang tuyen tinh: tat tonemap/suong (ACES nen chenh lech nho cua probe ve 0 sau luong tu 8 bit)
    CVar* cvTonemap = CVarRegistry::find("r.tonemap");
    CVar* cvFog = CVarRegistry::find("r.fog");
    REQUIRE(cvTonemap != nullptr);
    REQUIRE(cvFog != nullptr);
    const bool tonemap0 = cvTonemap->asBool(), fog0 = cvFog->asBool();
    cvTonemap->setBool(false);
    cvFog->setBool(false);
    {
        ResourceSystem res;
        REQUIRE(res.init(ResourceConfig{}));
        REQUIRE(res.mountPak(path) >= 0);
        renderer::SceneRenderer sr;
        renderer::SceneRendererConfig cfg;
        REQUIRE(sr.init(dev, &res, cfg));
        TextureDesc td;
        td.format = dev->caps().swapchainFormat;
        if (td.format == Format::Undefined) td.format = Format::BGRA8_UNORM;
        td.width = td.height = 256;
        td.usage = TextureUsage::RenderTarget | TextureUsage::TransferSrc;
        const TextureHandle color = dev->createTexture(td);
        td.format = Format::D32_FLOAT;
        td.usage = TextureUsage::DepthStencil;
        const TextureHandle depth = dev->createTexture(td);
        REQUIRE(color.isValid());
        REQUIRE(depth.isValid());
        const renderer::SceneHandle hs = sr.addScene(makeAssetId("scenes/ground"));
        REQUIRE(hs.isValid());
        sr.waitScene();
        CHECK(sr.isSceneReady());
        // camera thap duoi mai (y = 2,5 < mai 5), nhin xuong vung dat trong bong (bong mai lech (-1,8, -1,35) so voi mai)
        renderer::SceneCamera cam;
        const float3 eye(-10.0f, 2.5f, -3.0f), target(-11.0f, 0.0f, -10.0f);
        cam.view = float4x4::lookAt(eye, target, float3::unitY());
        cam.proj = float4x4::perspectiveReverseZInfinite(radians(50.0f), 1.0f, 0.1f);
        cam.position = eye;
        cam.tanHalfFovY = std::tan(radians(25.0f));
        renderer::SceneRenderTarget rt;
        rt.color = color;
        rt.depth = depth;
        rt.width = rt.height = 256;
        rt.preRotation = float4x4::identity();
        renderer::SceneLighting light = sr.defaultLighting();
        f32 t = 0.0f;
        auto brightness = [&](i32 shadowMode, bool staticOn, bool probesOn) -> f64 {
            cvShadow->setInt(shadowMode);
            cvStatic->setBool(staticOn);
            cvProbes->setBool(probesOn);
            Vector<u8> px(systemAllocator(), MemTag::Renderer);
            u32 w = 0, h = 0;
            for (int i = 0; i < 2; ++i) { // frame 1 upload texture bong tinh + tao bind group; frame 2 do
                t += 1.0f / 60.0f;
                REQUIRE(dev->beginFrame());
                sr.render(rt, cam, light, t);
                if (i == 1) {
                    REQUIRE(dev->readbackTexture(color, px, w, h));
                }
                dev->endFrame();
            }
            REQUIRE(w == 256);
            f64 sum = 0.0;
            u32 n = 0;
            for (u32 y = 112; y < 176; ++y) { // vung giua-duoi: dat trong bong mai
                for (u32 x = 96; x < 160; ++x) {
                    const u8* p = &px[(static_cast<usize>(y) * w + x) * 4];
                    sum += static_cast<f64>(p[0]) + p[1] + p[2];
                    ++n;
                }
            }
            return sum / (3.0 * n);
        };
        const f64 none = brightness(0, false, false);
        const renderer::SceneRenderStats& st = sr.stats();
        CHECK(st.shadowMode == 0);
        CHECK_FALSE(st.staticShadow);
        CHECK(st.probeScenes == 1);
        const f64 staticOnly = brightness(0, true, false);
        CHECK(sr.stats().staticShadow);
        const f64 csmOnly = brightness(2, false, false);
        CHECK(sr.stats().cascades == 2);
        CHECK(sr.stats().shadowCasters > 0);
        CHECK(sr.stats().shadowDraws > 0);
        const f64 probesOnly = brightness(0, false, true);
        CHECK(sr.stats().probedInstances > 0);
        MESSAGE("do sang dat duoi mai: khong bong ", none, ", bong tinh ", staticOnly, ", CSM ", csmOnly, ", probe ", probesOnly);
        CHECK(none > 40.0);
        CHECK(staticOnly < none * 0.85);
        CHECK(csmOnly < none * 0.85);
        CHECK(probesOnly < none); // duoi mai probe sky visibility thap -> ambient giam
        dev->destroyTexture(color);
        dev->destroyTexture(depth);
        sr.shutdown();
    }
    cvShadow->setInt(shadow0);
    cvStatic->setBool(static0);
    cvProbes->setBool(probes0);
    cvTonemap->setBool(tonemap0);
    cvFog->setBool(fog0);
    destroyDevice(dev);
}
