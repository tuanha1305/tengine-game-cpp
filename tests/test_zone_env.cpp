// Moi truong zone (ZoneEnv, docs/02 §4.10) va cau noi lacduong (--lacmap): evalZoneEnv tren blob tong hop (lich 4 moc,
// blend profile, mat troi quay theo gio, suong Unity + he so aerial) va pak cook tu fixture tests/assets/lacmap
// (ctest te_cooker_lacmap): scene co env/<zone>, lightmap ST theo instance, material lightmap/specular/wind/glow, bake dem
// (NightBake), nuoc do sau mau (WaterDepth + bed depth raster tu terrain), mesh uv1.
#include <te/platform/platform.h>
#include <te/renderer/zone_env.h>
#include <te/resource/asset_views.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>

#include <doctest/doctest.h>

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace te;
using namespace te::resource;
using namespace te::renderer;

namespace {

Vector<u8> makeEnvBlob(bool cycle, bool rain) {
    ZoneEnvHeader h;
    h.header.type = static_cast<u16>(AssetType::ZoneEnv);
    h.header.flags = ZoneEnvFlag_Fog | (cycle ? ZoneEnvFlag_Cycle : 0u) | (rain ? ZoneEnvFlag_RainSupported : 0u);
    h.sunDir = normalize(float3(0.527f, 0.600f, -0.602f));
    h.sunIntensity = 1.2f;
    h.sunColor = float4(1.0f, 0.886f, 0.741f, 0.0f);
    h.fog = float4(3.0f, 30.0f, 50.0f, 0.0282f);
    h.fogColor = float4(0.39f, 0.55f, 1.0f, 1.0f);
    h.ambient = float4(0.63f, 0.76f, 0.93f, 1.5f);
    h.schedule = float4(4.0f, 8.0f, 16.0f, 20.0f);
    h.scheduleSlot[0] = 1;
    h.scheduleSlot[1] = 2;
    h.scheduleSlot[2] = 3;
    h.scheduleSlot[3] = 0;
    const u32 count = rain ? 5u : 4u;
    h.profileCount = count;
    h.profilesOffset = static_cast<u32>(alignUp(sizeof(ZoneEnvHeader), static_cast<usize>(16)));
    h.header.size = h.profilesOffset + count * static_cast<u32>(sizeof(ZoneEnvProfile));
    Vector<u8> blob;
    blob.resize(h.header.size, 0);
    std::memcpy(blob.data(), &h, sizeof(h));
    const float3 hazes[4] = {{0.01f, 0.02f, 0.05f}, {0.05f, 0.4f, 0.98f}, {0.13f, 0.26f, 1.0f}, {0.22f, 0.08f, 0.01f}};
    for (u32 i = 0; i < count; ++i) {
        ZoneEnvProfile p;
        const u32 slot = i < 4 ? i : 14u; // profile mua ban ngay
        p.slot = slot;
        p.flags = slot == 0 ? ZoneEnvProfileFlag_Night : 0u;
        p.night = slot == 0 ? 1.0f : slot == 1 ? 0.31f : slot == 3 ? 0.16f : 0.0f;
        p.sun = float4(1.0f, 0.886f, 0.741f, 0.8f);
        const float3 hz = hazes[slot & 3u];
        p.haze = float4(hz.x, hz.y, hz.z, 1.0f);
        p.mountains = float4(0.93f, 0.94f, 1.0f, 1.0f);
        p.fogHigh = float4(slot == 14 ? 0.0631f : 0.0282f, 30.0f, 50.0f, 0.0f);
        p.fogLow = float4(0.001f, 30.0f, 80.0f, 0.0f);
        p.sky = slot == 2 ? makeAssetId("textures/sky_day") : kInvalidAssetId;
        std::memcpy(blob.data() + h.profilesOffset + i * sizeof(ZoneEnvProfile), &p, sizeof(p));
    }
    return blob;
}

bool lacmapPak(char* path, usize n) {
    std::snprintf(path, n, "%s/cooked_test/lacmap/mini.pak", TE_TEST_BINARY_DIR);
    if (!platform::fileExists(path)) {
        MESSAGE("bo qua: chua co ", path, " (chay ctest te_cooker_lacmap truoc)");
        return false;
    }
    return true;
}

} // namespace

TEST_CASE("env: evalZoneEnv - lich 4 moc, blend profile, mat troi theo gio, suong Unity + aerial") {
    const Vector<u8> blob = makeEnvBlob(true, true);
    const ZoneEnvView v = ZoneEnvView::parse(blob.span());
    REQUIRE(v.valid());
    CHECK(v.header->profileCount == 5);
    REQUIRE(v.profile(2) != nullptr);
    CHECK(v.profile(2)->sky == makeAssetId("textures/sky_day"));
    CHECK(v.profile(7) == nullptr);

    SceneLighting light;
    ZoneEnvInput in;
    ZoneEnvResult r;
    // 12h: giua DAY (slot 2) va DUSK (slot 3), chua bat dau chuyen (t = 0)
    in.hour = 12.0f;
    in.focusDistance = 20.0f;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &r));
    CHECK(light.envMode);
    CHECK(light.exposure == 0.0f); // khong tonemap
    CHECK(r.slotA == 2);
    CHECK(r.slotB == 3);
    CHECK(r.t == doctest::Approx(0.0f));
    CHECK(r.night == doctest::Approx(0.0f));
    CHECK(r.skyA == makeAssetId("textures/sky_day"));
    // mat troi: rgb * cuong do 0.8 * 0.57 (troi quang); ambient ngay 0xe1ebfc (linear) * 0.8
    CHECK(light.envSun.x == doctest::Approx(1.0f * 0.8f * 0.57f).epsilon(1e-3));
    CHECK(light.envSun.z == doctest::Approx(0.741f * 0.8f * 0.57f).epsilon(1e-3));
    CHECK(light.envAmbient.x == doctest::Approx(0.7529f * 0.8f).epsilon(0.02));
    CHECK(light.envAmbient.z == doctest::Approx(0.9734f * 0.8f).epsilon(0.02));
    CHECK(light.envHaze.z == doctest::Approx(1.0f));
    CHECK(light.fogColor.z == doctest::Approx(1.0f));
    // 12h: goc = (12-6)*pi/12 = 90 do -> huong goc giu nguyen
    CHECK(light.lightDir.x == doctest::Approx(0.527f).epsilon(0.01));
    CHECK(light.lightDir.y == doctest::Approx(0.600f).epsilon(0.01));
    // suong: mode 3, mat do profile High, he so aerial = (0.16/0.0282 + 3.8) / 20
    CHECK(light.envFogMode == 3);
    CHECK(light.envFogRate == doctest::Approx(0.0282f));
    CHECK(light.envAerial);
    CHECK(light.envFogScale == doctest::Approx((0.16f / 0.0282f + 3.8f) / 20.0f).epsilon(1e-3));
    CHECK(light.envTint.x == doctest::Approx(0.93f));

    // 14h: giua moc 12 (= 16 - 4 vi slot dich = 3) va 16 -> t = 0.5, dem = lerp(0, .16, .5)
    in.hour = 14.0f;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &r));
    CHECK(r.slotA == 2);
    CHECK(r.slotB == 3);
    CHECK(r.t == doctest::Approx(0.5f));
    CHECK(r.night == doctest::Approx(0.08f));
    CHECK(light.envHaze.x == doctest::Approx(0.5f * (0.13f + 0.22f)).epsilon(1e-3));

    // 0h: moc ke tiep 4h (slot 1), moc truoc 20h (-4) -> NIGHT -> DAWN, t = 0, dem = 1; mat troi khong xuong duoi 0.16
    in.hour = 0.0f;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &r));
    CHECK(r.slotA == 0);
    CHECK(r.slotB == 1);
    CHECK(r.t == doctest::Approx(0.0f));
    CHECK(r.night == doctest::Approx(1.0f));
    CHECK(light.lightDir.y >= 0.16f - 1e-4f);
    CHECK(light.envAmbient.x < 0.3f); // palette dem * (0.8 - 0.36)
    // 22h = truoc nua dem: lich quay vong (next < 0 -> moc 4h + 24)
    in.hour = 22.0f;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &r));
    CHECK(r.slotA == 0);
    CHECK(r.slotB == 1);

    // tier Low -> mat do fogLow
    in.hour = 12.0f;
    in.qualityTier = 0;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &r));
    CHECK(light.envFogRate == doctest::Approx(0.001f));
    in.qualityTier = 2;

    // mua: co profile slot 14 (ban ngay) -> dung mat do mua, mat troi x0.3, ambient x0.79; slot 15 thieu -> ve troi quang
    in.weather = ZoneWeather::Rain;
    in.hour = 12.0f;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &r));
    CHECK(r.cloud);
    CHECK(light.envSun.x == doctest::Approx(0.8f * 0.3f).epsilon(1e-3));
    CHECK(light.envAmbient.x == doctest::Approx(0.7529f * 0.8f * 0.79f).epsilon(0.02));
    // tuyet: khong ho tro -> suong theo kich thuoc canh, khong aerial, haze xam
    in.weather = ZoneWeather::Snow;
    in.sceneSpan = 200.0f;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &r));
    CHECK_FALSE(light.envAerial);
    CHECK(light.envFogRate == doctest::Approx(0.59f / 200.0f));
    CHECK(light.envFogScale == 1.0f);
    CHECK(light.envSnow == 1.0f);
    in.weather = ZoneWeather::Sand;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &r));
    CHECK(light.envSnow == 0.0f);
    CHECK(light.envFogRate == doctest::Approx(1.07f / 200.0f));
    CHECK(light.envHaze.x > light.envHaze.z);
    in.weather = ZoneWeather::Fog;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &r));
    CHECK(light.envFogRate == doctest::Approx(1.14f / 200.0f));

    // khong cycle: co dinh profile slot 2 (ban ngay), dem = 0
    const Vector<u8> fixedBlob = makeEnvBlob(false, false);
    in = ZoneEnvInput{};
    in.hour = 2.0f;
    REQUIRE(evalZoneEnv(fixedBlob.span(), in, light, &r));
    CHECK(r.slotA == 2);
    CHECK(r.slotB == 2);
    CHECK(r.night == 0.0f);

    // blob hong / rong
    Vector<u8> bad;
    bad.resize(16, 0);
    CHECK_FALSE(evalZoneEnv(bad.span(), in, light, &r));
    CHECK_FALSE(evalZoneEnv(Span<const u8>(), in, light, &r));
}

TEST_CASE("env: event chon nhom theo profile, khong dung slot lam chi so lightmap") {
    Vector<u8> blob = makeEnvBlob(false, false);
    auto* h = reinterpret_cast<ZoneEnvHeader*>(blob.data());
    h->header.flags |= ZoneEnvFlag_Event;
    auto* profiles = reinterpret_cast<ZoneEnvProfile*>(blob.data() + h->profilesOffset);
    profiles[1].bakeGroup = 2;
    profiles[3].bakeGroup = 4;
    ZoneEnvInput in;
    SceneLighting light;
    ZoneEnvResult result;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &result));
    CHECK(result.slotA == 0);
    in.eventA = 1;
    in.eventB = 3;
    in.eventBlend = 0.25f;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &result));
    CHECK(light.bakeGroupA == 2);
    CHECK(light.bakeGroupB == 4);
    CHECK(light.bakeBlend == 0.25f);
    CHECK(light.envHaze.x == doctest::Approx(0.05f * 0.75f + 0.22f * 0.25f));
    in.eventB = 99;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &result));
    CHECK(light.bakeGroupB == 2);
    CHECK(light.bakeBlend == 0.0f);
}

TEST_CASE("env: profile tuyet 16..19 thay the profile troi quang khi zone ho tro") {
    Vector<u8> blob = makeEnvBlob(true, false);
    auto* h = reinterpret_cast<ZoneEnvHeader*>(blob.data());
    h->header.flags |= ZoneEnvFlag_SnowSupported;
    auto* profiles = reinterpret_cast<ZoneEnvProfile*>(blob.data() + h->profilesOffset);
    for (u32 i = 0; i < 4; ++i) profiles[i].slot = i + 16;
    ZoneEnvInput in;
    in.weather = ZoneWeather::Snow;
    SceneLighting light;
    ZoneEnvResult result;
    REQUIRE(evalZoneEnv(blob.span(), in, light, &result));
    CHECK(result.slotA == 18);
    CHECK(result.slotB == 19);
    CHECK(light.envSnow == 1.0f);
    CHECK(light.envAerial);
}

TEST_CASE("env: zoneFogScale - duong pho = 1, camera tren cao thua dan, mode linear theo start/end") {
    CHECK(zoneFogScale(2.0f, 3, 0.0282f, 30.0f, 50.0f) == 1.0f);
    CHECK(zoneFogScale(20.0f, 3, 0.0282f, 30.0f, 50.0f) == doctest::Approx(9.4738f / 20.0f).epsilon(1e-3));
    CHECK(zoneFogScale(200.0f, 2, 0.0282f, 30.0f, 50.0f) == doctest::Approx((0.12f / 0.0282f + 3.8f) / 200.0f).epsilon(1e-3));
    CHECK(zoneFogScale(100.0f, 1, 0.0f, 30.0f, 50.0f) == doctest::Approx(36.4f / 100.0f).epsilon(1e-3));
    CHECK(zoneFogScale(100.0f, 3, 1.0f, 0.0f, 0.0f) == doctest::Approx(4.0f / 100.0f).epsilon(1e-3)); // bound toi thieu 4 m
}

TEST_CASE("lacmap: pak cook tu fixture tests/assets/lacmap (cooker --lacmap): env, lightmap ST, material, uv1") {
    char path[512];
    if (!lacmapPak(path, sizeof(path))) return;
    ResourceSystem res;
    REQUIRE(res.init(ResourceConfig{}));
    REQUIRE(res.mountPak(path) >= 0);
    Vector<u8> sceneBlob;
    REQUIRE(res.loadBlob(makeAssetId("scenes/mini"), sceneBlob, AssetType::Scene));
    const SceneView sv = SceneView::parse(sceneBlob.span());
    REQUIRE(sv.valid());
    CHECK(sv.header->environment == makeAssetId("env/mini"));

    // env/<zone>: 4 profile, ban ngay co anh troi, mat troi = -forward cua Directional light
    Vector<u8> envBlob;
    REQUIRE(res.loadBlob(sv.header->environment, envBlob, AssetType::ZoneEnv));
    const ZoneEnvView ev = ZoneEnvView::parse(envBlob.span());
    REQUIRE(ev.valid());
    CHECK(ev.header->profileCount == 4);
    CHECK((ev.header->header.flags & ZoneEnvFlag_Cycle) != 0);
    CHECK((ev.header->header.flags & ZoneEnvFlag_Fog) != 0);
    CHECK(ev.header->fog.x == doctest::Approx(3.0f));
    CHECK(ev.header->fog.w == doctest::Approx(0.0282f));
    CHECK(ev.header->sunDir.x == doctest::Approx(0.5f / std::sqrt(0.25f + 0.36f + 0.36f)).epsilon(1e-3));
    CHECK(ev.header->sunIntensity == doctest::Approx(1.2f));
    REQUIRE(ev.profile(2) != nullptr);
    CHECK(ev.profile(2)->sky != kInvalidAssetId);
    CHECK(res.hasAsset(ev.profile(2)->sky));
    CHECK(ev.profile(0)->sky == kInvalidAssetId);
    CHECK((ev.profile(0)->flags & ZoneEnvProfileFlag_Night) != 0);
    CHECK(ev.profile(2)->haze.z == doctest::Approx(1.0f));
    CHECK(ev.profile(2)->fogLow.x == doctest::Approx(0.001f));
    Vector<u8> lutBlob;
    REQUIRE(res.loadBlob(ev.profile(2)->lut, lutBlob, AssetType::Texture));
    const auto lut = TextureView::parse(lutBlob.span());
    REQUIRE(lut.valid());
    CHECK(lut.header->format == static_cast<u8>(rhi::Format::RGBA8_UNORM));
    CHECK(lut.header->width == 1024);
    CHECK(lut.header->height == 32);
    CHECK(ev.profile(0)->lut == kInvalidAssetId);
    SceneLighting light;
    ZoneEnvResult r;
    ZoneEnvInput in;
    REQUIRE(evalZoneEnv(envBlob.span(), in, light, &r));
    CHECK(r.slotA == 2);
    CHECK(r.lutA == ev.profile(2)->lut);
    CHECK(r.lutB == ev.profile(3)->lut);
    CHECK(light.envMode);

    // renderable: wall 2 instance (<= merge 4 -> gop: ST da nuong vao uv1), lop nen troi (Backdrop + Sky), skybox (Sky)
    u32 backdrops = 0, skies = 0, lightmapped = 0, specular = 0, windGlow = 0, uv1Meshes = 0, splats = 0, waters = 0, nightBaked = 0;
    for (const SceneRenderable& sr : sv.renderables()) {
        if (sr.flags & SceneRenderableFlag_Backdrop) ++backdrops;
        if (sr.flags & SceneRenderableFlag_Sky) ++skies;
        Vector<u8> mb;
        REQUIRE(res.loadBlob(sr.material, mb, AssetType::Material));
        const MaterialView mv = MaterialView::parse(mb.span());
        REQUIRE(mv.valid());
        const u32 f = mv.header->header.flags;
        if (f & MaterialFlag_Lightmap) {
            ++lightmapped;
            CHECK(mv.header->lightmapTexture != kInvalidAssetId);
            CHECK((f & MaterialFlag_LightmapMask) != 0);
            CHECK(res.hasAsset(mv.header->maskTexture));
            Vector<u8> meshBlob;
            REQUIRE(res.loadBlob(sr.mesh, meshBlob, AssetType::Mesh));
            const MeshView mesh = MeshView::parse(meshBlob.span());
            REQUIRE(mesh.valid());
            if (mesh.header->header.flags & MeshFlag_HasUv1) ++uv1Meshes;
        }
        if (f & MaterialFlag_LightmapSpecular) {
            ++specular;
            CHECK(std::strcmp(mv.header->name, "wall") == 0);
            CHECK(mv.header->layerTiling.w == doctest::Approx(14.9f));
            CHECK(mv.header->extra.x == doctest::Approx(0.34f));
            CHECK(std::fabs(length(float3(mv.header->layerTiling.x, mv.header->layerTiling.y, mv.header->layerTiling.z)) - 1.0f) < 1e-3f);
        }
        if ((f & MaterialFlag_Wind) && (f & MaterialFlag_Glow)) {
            ++windGlow;
            CHECK(std::strncmp(mv.header->name, "shu_leaf", 8) == 0);
            CHECK(mv.header->templateId == static_cast<u8>(MaterialTemplate::AlphaTest));
            CHECK(mv.header->alphaCutoff == doctest::Approx(0.4f));
            CHECK((f & MaterialFlag_DoubleSided) != 0);
        }
        if (f & MaterialFlag_Splat) {
            ++splats;
            CHECK((f & MaterialFlag_TwoSidedLit) != 0);
            CHECK(mv.header->layerTiling.x == doctest::Approx(4.0f));
            CHECK((f & MaterialFlag_NightBake) == 0); // terrain: khong bake dem (dung chung layerTextures)
        }
        if (f & MaterialFlag_NightBake) {
            ++nightBaked;
            CHECK((f & MaterialFlag_Lightmap) != 0);
            CHECK((f & MaterialFlag_NightMask) != 0);
            CHECK(res.hasAsset(mv.header->layerTextures[0]));
            CHECK(res.hasAsset(mv.header->layerTextures[1]));
            CHECK(mv.header->layerTextures[0] != mv.header->lightmapTexture);
        }
        if (mv.header->templateId == static_cast<u8>(MaterialTemplate::Water)) {
            ++waters;
            // water/profiles.json kind depth -> WaterDepth: waveA/waveB + bed raster tu dat (edge 24 m, cao do -2..4)
            CHECK((f & MaterialFlag_WaterDepth) != 0);
            CHECK((f & MaterialFlag_WaterBed) != 0);
            CHECK((f & MaterialFlag_WaterCube) != 0);
            Vector<u8> cubeBlob;
            REQUIRE(res.loadBlob(mv.header->layerTextures[3], cubeBlob, AssetType::Texture));
            const TextureView cube = TextureView::parse(cubeBlob.span());
            REQUIRE(cube.valid());
            REQUIRE(cube.header->format == static_cast<u8>(rhi::Format::RGBA8_SRGB));
            REQUIRE(cube.header->width == 12);
            REQUIRE(cube.header->height == 8);
            const u8* atlas = cubeBlob.data() + cube.header->mipOffset[0];
            for (u32 face = 0; face < 6; ++face) {
                // Pixel (1, 2) phan biet ca thu tu mat, lat truc va hoan doi x/y.
                const u32 x = (face % 3) * 4 + 1, y = (face / 3) * 4 + 2;
                const u8* px = atlas + (y * 12 + x) * 4;
                CHECK(px[0] == 20 + face * 30);
                CHECK(px[1] == 64);
                CHECK(px[2] == 128);
            }
            CHECK(res.hasAsset(mv.header->layerTextures[0]));
            CHECK(res.hasAsset(mv.header->layerTextures[1]));
            CHECK(mv.header->layerTiling.x == doctest::Approx(0.02f));
            CHECK(mv.header->layerTiling.z == doctest::Approx(-0.02f));
            CHECK(mv.header->extra.z == doctest::Approx(0.02f));
            CHECK(mv.header->extra2.y == doctest::Approx(-0.6f));
            CHECK(mv.header->extra3.w == doctest::Approx(600.0f));
            CHECK(mv.header->extra4.x == doctest::Approx(0.075f));
            CHECK(mv.header->extra4.w == doctest::Approx(4.0f));
            CHECK(mv.header->extra5.x == doctest::Approx(-12.0f));
            CHECK(mv.header->extra5.z == doctest::Approx(24.0f));
            CHECK(mv.header->extra5.w == doctest::Approx(-2.0f));
            CHECK(mv.header->baseColor.y == doctest::Approx(0.1329f).epsilon(0.01)); // sRGB 0.4 -> linear
            // bed: RGBA8 khong nen, hi/lo depth16; tai pool (x -5, z 0) dat quad y = -0.1 -> z = (4 + 0.1)/6
            Vector<u8> bedBlob;
            REQUIRE(res.loadBlob(mv.header->layerTextures[2], bedBlob, AssetType::Texture));
            const TextureView tv = TextureView::parse(bedBlob.span());
            REQUIRE(tv.valid());
            CHECK(tv.header->format == static_cast<u8>(rhi::Format::RGBA8_UNORM));
            CHECK(tv.header->width == 1024);
            const u8* mip0 = bedBlob.data() + tv.header->mipOffset[0];
            auto bedZ = [&](f32 x, f32 z) {
                const u32 ix = static_cast<u32>((x + 12.0f) / 24.0f * 1024.0f), iz = static_cast<u32>((z + 12.0f) / 24.0f * 1024.0f);
                const u8* px = mip0 + (static_cast<usize>(iz) * 1024u + ix) * 4u;
                return static_cast<f32>(px[0] * 256u + px[1]) / 65535.0f;
            };
            CHECK(bedZ(-5.0f, 0.0f) == doctest::Approx(4.1f / 6.0f).epsilon(0.002));
            CHECK(bedZ(10.0f, 10.0f) == doctest::Approx(4.0f / 6.0f).epsilon(0.002)); // apron y = 0
            CHECK(bedZ(0.0f, 0.0f) == doctest::Approx(4.1f / 6.0f).epsilon(0.002));
        }
        if (f & MaterialFlag_Backdrop) CHECK((sr.flags & SceneRenderableFlag_Backdrop) != 0);
    }
    CHECK(backdrops == 1);
    CHECK(skies == 2); // skybox + lop nen troi
    CHECK(lightmapped >= 2); // wall (gop) + shu_leaf + ground
    CHECK(uv1Meshes == lightmapped);
    CHECK(specular == 1);
    CHECK(windGlow == 1);
    CHECK(splats == 1);
    CHECK(waters == 1);
    CHECK(nightBaked >= 1); // wall (gop) + shu_leaf: nhom lightmap 1 (dem)
    // material troi (kind sky) bi bo: khong co material ten SkyCube
    CHECK_FALSE(res.hasAsset(makeAssetId("materials/mini/SkyCube")));
}
