#include "viewer_app.h"

#include <te/core/analytics.h>
#include <te/core/crash.h>
#include <te/core/cvar.h>
#include <te/core/memory/allocator.h>
#include <te/resource/asset_views.h>
#include <te/platform/platform.h>
#include <cmath>

#include <cstdio>
#include <cstring>
#include <lua.h>
#include <lualib.h>

using namespace te;
using namespace te::rhi;

namespace {
const char* weatherName(renderer::ZoneWeather weather) {
    switch (weather) {
    case renderer::ZoneWeather::Rain: return "rain";
    case renderer::ZoneWeather::Snow: return "snow";
    case renderer::ZoneWeather::Sand: return "sand";
    case renderer::ZoneWeather::Fog: return "fog";
    default: return "clear";
    }
}

const char* debugViewName(i32 v) {
    static const char* names[] = {"tat", "normal", "albedo", "uv", "anh sang", "LOD", "HLOD", "bong", "probe"};
    return v >= 0 && v < 9 ? names[v] : "?";
}
// te.zone.* (Luau): upvalue 1 = ViewerApp*
ViewerApp* appOf(lua_State* L) { return static_cast<ViewerApp*>(lua_touserdata(L, lua_upvalueindex(1))); }
int l_equip(lua_State* L) {
    lua_pushboolean(L, appOf(L)->equipItem(luaL_checkstring(L, 1)));
    return 1;
}
int l_unequip(lua_State* L) {
    lua_pushboolean(L, appOf(L)->clearSlot(luaL_checkstring(L, 1)));
    return 1;
}
int l_actorState(lua_State* L) {
    lua_pushstring(L, appOf(L)->actorState());
    return 1;
}
int l_playAction(lua_State* L) {
    lua_pushboolean(L, appOf(L)->playAction(luaL_checkstring(L, 1), lua_toboolean(L, 2) != 0));
    return 1;
}
int l_rate(lua_State* L) {
    lua_pushboolean(L, appOf(L)->setPlaybackRate(static_cast<f32>(luaL_checknumber(L, 1))));
    return 1;
}
int l_zoneSwitch(lua_State* L) {
    ViewerApp* app = appOf(L);
    const char* name = luaL_checkstring(L, 1);
    const u32 zoneId = luaL_optunsigned(L, 2, 0);
    const bool hasSpawn = lua_gettop(L) >= 5;
    const float3 spawn(static_cast<f32>(luaL_optnumber(L, 3, 0.0)), static_cast<f32>(luaL_optnumber(L, 4, 0.0)),
                       static_cast<f32>(luaL_optnumber(L, 5, 0.0)));
    lua_pushboolean(L, app && app->requestZone(name, zoneId, spawn, hasSpawn) ? 1 : 0);
    return 1;
}
int l_zoneName(lua_State* L) {
    ViewerApp* app = appOf(L);
    lua_pushstring(L, app ? app->zoneName() : "");
    return 1;
}
int l_zoneSwitching(lua_State* L) {
    ViewerApp* app = appOf(L);
    lua_pushboolean(L, app && app->zoneSwitching() ? 1 : 0);
    return 1;
}
int l_zoneId(lua_State* L) {
    ViewerApp* app = appOf(L);
    lua_pushunsigned(L, app ? app->mmo().zoneId() : 0u);
    return 1;
}
} // namespace

void ViewerApp::registerLuauExtra(lua_State* L, void* user) {
    ViewerApp* app = static_cast<ViewerApp*>(user);
    framework::registerLuauNetExtra(L, &app->m_luauNet);
    lua_getglobal(L, "te");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_setglobal(L, "te");
        lua_getglobal(L, "te");
    }
    static const luaL_Reg fns[] = {{"switch", &l_zoneSwitch}, {"name", &l_zoneName}, {"switching", &l_zoneSwitching},
                                   {"id", &l_zoneId}, {nullptr, nullptr}};
    lua_createtable(L, 0, 4);
    for (const luaL_Reg* f = fns; f->name; ++f) {
        lua_pushlightuserdata(L, app);
        lua_pushcclosure(L, f->func, f->name, 1);
        lua_setfield(L, -2, f->name);
    }
    lua_setfield(L, -2, "zone");
    static const luaL_Reg actorFns[] = {{"equip", l_equip}, {"unequip", l_unequip}, {"state", l_actorState},
                                        {"play", l_playAction}, {"rate", l_rate}, {nullptr, nullptr}};
    lua_createtable(L, 0, 5);
    for (const auto* f = actorFns; f->name; ++f) {
        lua_pushlightuserdata(L, app);
        lua_pushcclosure(L, f->func, f->name, 1);
        lua_setfield(L, -2, f->name);
    }
    lua_setfield(L, -2, "character");
    lua_pop(L, 1);
}

bool ViewerApp::requestZone(const char* scene, u32 netZoneId, float3 spawn, bool hasSpawn) {
    if (!scene || !scene[0] || zoneSwitching() || m_world.stats().zoneSwitching) return false;
    std::snprintf(m_pendingZoneName, sizeof(m_pendingZoneName), "%s", scene);
    m_pendingZoneId = netZoneId;
    m_pendingZoneSpawn = spawn;
    m_pendingZoneHasSpawn = hasSpawn;
    return true;
}

void ViewerApp::updateZoneSwitch() {
    if (m_pendingZoneName[0] && !m_world.stats().zoneSwitching) {
        world::ZoneDesc zd;
        zd.name = m_pendingZoneName;
        zd.npcs = m_npc;
        zd.npcClipSpeed = m_animSpeed;
        zd.quests = &m_questSrc;
        zd.audio = m_audio.isInitialized();
        const Stopwatch sw;
        const world::ZoneHandle h = m_world.switchZone(zd);
        if (!h.isValid()) {
            TE_LOG_ERROR("sample", "doi zone: khong nap duoc zone '%s'", m_pendingZoneName);
            m_pendingZoneName[0] = '\0';
            return;
        }
        m_zone1 = h;
        m_zoneSwitchActive = true;
        std::snprintf(m_zoneName, sizeof(m_zoneName), "%s", m_pendingZoneName);
        m_pendingZoneName[0] = '\0';
        // nguoi choi: dat tai spawn (vat ly da doi sang zone moi) - co server thi S2C_ZoneReady dat lai sau
        if (m_pendingZoneHasSpawn && world::valid(m_player) && m_world.registry().valid(m_player)) {
            float3 p = m_pendingZoneSpawn, hit;
            if (m_world.pickGround(p + float3(0.0f, 2.0f, 0.0f), float3(0.0f, -1.0f, 0.0f), 8.0f, hit, p.y) ||
                m_world.pickGround(p + float3(0.0f, 100.0f, 0.0f), float3(0.0f, -1.0f, 0.0f), 400.0f, hit, p.y)) {
                p = hit;
            }
            world::setLocalPosition(m_world.registry(), m_player, p);
            m_world.registry().get<world::NavAgent>(m_player).count = 0;
            m_rig.target = p + float3(0.0f, 1.5f, 0.0f);
        }
        const bool online = m_mmo.inZone();
        if (online && m_pendingZoneId) m_mmo.enterZone(m_pendingZoneId);
        if (m_ui.isInitialized() && m_uiScreen.isValid()) m_ui.set(m_uiScreen, "hud.zone", m_zoneName);
        TE_LOG_INFO("sample", "doi zone -> '%s' (net zone %u, %s): switchZone %.1f ms, pak mount %u", m_zoneName, m_pendingZoneId,
                    online ? "co server" : "offline", sw.elapsedMs(), m_res.paksMounted());
    }
    if (m_zoneSwitchActive && !m_world.stats().zoneSwitching) {
        m_zoneSwitchActive = false;
        const world::ZoneInfo* zi = m_world.zone(m_zone1);
        m_scene1 = zi ? zi->scene : renderer::SceneHandle{};
        refreshEnvironment();
        const renderer::SceneRenderStats& s = m_renderer.stats();
        TE_LOG_INFO("sample", "doi zone xong: '%s' san sang, zone cu da go; GPU cache %.1f MB, %u mesh %u tex, pak mount %u, RSS %.0f MB",
                    m_zoneName, static_cast<double>(s.gpuVertexBytes + s.gpuIndexBytes + s.gpuTextureBytes) / 1e6, s.meshes,
                    s.textures, m_res.paksMounted(), static_cast<double>(platform::queryProcessResidentBytes()) / 1e6);
        if (m_script.isInitialized()) {
            const script::ScriptArg args[1] = {script::ScriptArg::string(m_zoneName)};
            m_script.emitArgs("zone:changed", Span<const script::ScriptArg>(args, 1));
        }
    }
}


bool ViewerApp::initResources() {
    JobSystem::Config jc; // auto: hardware_concurrency - 2, toi da 6
    if (!m_jobs.init(jc)) {
        return false;
    }
    resource::ResourceConfig rc;
    rc.allowReferenceAssets = true; // sample dev; build ship tat qua TE_ALLOW_REFERENCE_ASSETS=OFF
    rc.jobs = &m_jobs;
    rc.pakMode = m_pakMode;
    rc.hotReload = m_hotReload;
    m_rssBefore = platform::queryProcessResidentBytes();
    TE_LOG_INFO("sample", "job system: %u worker; nap scene %s; pak %s%s", m_jobs.workerCount(),
                m_syncLoad ? "dong bo" : "async", resource::pakOpenModeName(m_pakMode),
                m_hotReload ? "; hot-reload bat" : "");
    return m_res.init(rc);
}

bool ViewerApp::init(Device* dev, Span<const char* const> pakPaths, const char* sceneName) {
    m_dev = dev;
    if (!initResources()) {
        return false;
    }
    for (const char* p : pakPaths) {
        if (m_res.mountPak(p) < 0) {
            return false;
        }
    }
    return initScene(sceneName);
}

bool ViewerApp::initWithManifest(Device* dev, const char* manifestPath, const char* sceneName) {
    m_dev = dev;
    if (!initResources() || !m_res.loadManifest(manifestPath)) {
        return false;
    }
    return mountZoneAndInit(sceneName);
}

bool ViewerApp::initWithManifestMemory(Device* dev, Span<const u8> manifestBytes,
                                       resource::ResourceSystem::PakOpener opener, void* user, const char* sceneName) {
    m_dev = dev;
    if (!initResources() || !m_res.loadManifestFromMemory(manifestBytes, "")) {
        return false;
    }
    m_res.setPakOpener(opener, user);
    return mountZoneAndInit(sceneName);
}

bool ViewerApp::mountZoneAndInit(const char* sceneName) {
    char path[256];
    std::snprintf(path, sizeof(path), "scenes/%s", sceneName);
    resource::ManifestAsset ma;
    if (!m_res.findManifestAsset(resource::makeAssetId(path), ma)) {
        TE_LOG_ERROR("sample", "manifest: khong co zone '%s'", sceneName);
        return false;
    }
    m_useManifest = true; // WorldSystem::loadZone mount/tra pak theo manifest
    return initScene(sceneName);
}

bool ViewerApp::initFromMemory(Device* dev, Span<const u8> pakBytes, const char* sceneName) {
    m_dev = dev;
    if (!initResources() || m_res.mountPakFromMemory(pakBytes) < 0) {
        return false;
    }
    return initScene(sceneName);
}

bool ViewerApp::initFromFile(Device* dev, platform::FileHandle file, u64 offset, u64 size, const char* sceneName) {
    m_dev = dev;
    if (!initResources()) {
        platform::closeFile(file);
        return false;
    }
    if (m_res.mountPakFromFile(file, offset, size, "<apk>") < 0) {
        return false; // PakFile da dong file
    }
    return initScene(sceneName);
}

bool ViewerApp::initScene(const char* sceneName) {
    Device* dev = m_dev;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 3;
    cfg.maxInstancesPerFrame = 16384;
    cfg.gpuBudgetBytes = static_cast<u64>(m_budgetMb) << 20;
    cfg.loadPriorityByDistance = m_loadPriority;
    cfg.loadNearDistance = m_nearDistance;
    cfg.hlod = m_hlodScale > 0.0f;
    cfg.hlodDistanceScale = m_hlodScale > 0.0f ? m_hlodScale : 1.0f;
    cfg.anisotropic = true; // muc theo CVar r.anisotropy
    if (!m_renderer.init(dev, &m_res, cfg)) {
        return false;
    }
    if (!m_blit.init(dev)) {
        TE_LOG_WARN("sample", "ScreenBlit: khong khoi tao duoc -> render scale 1");
    }
    {
        renderer::GovernorConfig gc;
        gc.memoryBudgetBytes = m_budgetMb > 0 ? (static_cast<u64>(m_budgetMb) << 20) * 3 : 0; // RSS ~3x ngan sach GPU
        m_governor.init(gc);
    }
    if (!m_debug.init(dev, cfg.framesInFlight)) {
        TE_LOG_WARN("sample", "debug overlay: khong khoi tao duoc -> tat HUD");
        m_hud = m_debugShapes = false;
    }
    if (m_uiOn) {
        ui::UiConfig uc;
        uc.framesInFlight = cfg.framesInFlight;
        if (!m_ui.init(dev, &m_res, uc)) {
            TE_LOG_WARN("sample", "ui: khong khoi tao duoc -> tat UI");
        }
    }
    if (m_vfxOn) {
        vfx::VfxConfig vc;
        vc.framesInFlight = cfg.framesInFlight;
        vc.halfRes = m_vfxHalf;
        vc.fillBudgetScreens = m_vfxBudget;
        vc.qualityTier = static_cast<u8>(renderer::appliedQualityTier()); // node lod="low,mid,high"
        if (!m_vfx.init(dev, &m_res, vc)) {
            TE_LOG_WARN("sample", "vfx: khong khoi tao duoc -> tat VFX");
        } else {
            m_vfx.setSoundCallback(&ViewerApp::vfxSoundThunk, this); // node sound="audio/..." -> AudioSystem (sau khi audio init)
        }
    }
    if (!m_world.init(world::WorldConfig{})) {
        return false;
    }
    m_world.attachRenderer(&m_renderer, &m_res);
    if (m_audioOn) {
        audio::AudioConfig ac;
        if (!m_audio.init(ac)) {
            TE_LOG_WARN("sample", "audio: khong mo duoc thiet bi -> tat am thanh");
        } else {
            m_world.attachAudio(&m_audio);
        }
    }
    script::ScriptConfig scriptCfg; // te.net / te.combat (framework) dang ky truoc sandbox; chi hoat dong khi --server
    m_luauNet.mmo = &m_mmo;
    m_luauNet.combat = &m_combat;
    scriptCfg.registerExtra = &ViewerApp::registerLuauExtra; // te.net/te.combat + te.zone
    scriptCfg.registerExtraUser = this;
    if (!m_script.init(scriptCfg)) {
        TE_LOG_WARN("sample", "script: khong khoi tao duoc Luau VM");
    } else {
        m_script.attachWorld(&m_world);
        if (m_audio.isInitialized()) m_script.attachAudio(&m_audio);
        if (m_ui.isInitialized()) m_script.attachUi(&m_ui);
        if (m_vfx.isInitialized()) m_script.attachVfx(&m_vfx);
    }
    bindInput();
    m_loadSw.reset();
    // Zone = scene + NPC (bang spawn) + collision/navmesh + bank am thanh + pak theo manifest (world::ZoneDesc)
    world::ZoneDesc zd;
    zd.name = sceneName;
    zd.npcs = m_npc;
    zd.npcClipSpeed = m_animSpeed;
    zd.quests = &m_questSrc;
    zd.audio = m_audio.isInitialized();
    m_zone1 = m_world.loadZone(zd);
    const world::ZoneInfo* zi = m_world.zone(m_zone1);
    if (!zi) {
        TE_LOG_ERROR("sample", "Khong nap duoc zone '%s'", sceneName);
        return false;
    }
    m_scene1 = zi->scene;
    refreshEnvironment();
    crash::breadcrumb("zone %s", sceneName);
    {
        const analytics::Field f[] = {analytics::fieldStr("zone", sceneName), analytics::fieldInt("npcs", zi->npcs),
                                      analytics::fieldFloat("load_ms", zi->loadMs),
                                      analytics::fieldStr("backend", rhi::backendName(m_dev->caps().backend)),
                                      analytics::fieldStr("gpu", m_dev->caps().gpuName)};
        analytics::emit("zone_load", Span<const analytics::Field>(f, 5));
    }
    if (m_useManifest) {
        TE_LOG_INFO("sample", "manifest: %u pak mount cho zone '%s' (%u asset)", m_res.paksMounted(), sceneName,
                    m_res.stats().assetsRegistered);
    }
    if (m_syncLoad) {
        m_renderer.waitScene();
    }
    if (m_syncLoad) {
        TE_LOG_INFO("sample", "nap dong bo: %.0f ms", m_loadSw.elapsedMs());
        m_readyLogged = true;
    }
    // animation: clip cua scene nay trong registry ("animations/<scene>/...")
    {
        char prefix[256];
        std::snprintf(prefix, sizeof(prefix), "animations/%s/", sceneName);
        const usize plen = std::strlen(prefix);
        m_res.forEachAsset([&](const resource::AssetInfo& a) {
            if (a.type == resource::AssetType::Animation && std::strncmp(a.path, prefix, plen) == 0) {
                m_clips.pushBack(a.id);
            }
        });
        if (m_animName && std::strcmp(m_animName, "none") == 0) {
            TE_LOG_INFO("sample", "anim: bind pose (%u clip trong pak)", static_cast<u32>(m_clips.size()));
        } else if (m_animName) {
            char apath[256];
            std::snprintf(apath, sizeof(apath), "animations/%s/%s", sceneName, m_animName);
            const resource::AssetId id = resource::makeAssetId(apath);
            for (usize i = 0; i < m_clips.size(); ++i) {
                if (m_clips[i] == id) m_clipCursor = static_cast<u32>(i);
            }
            m_renderer.playAnimation(m_scene1, id, true, m_animSpeed);
            TE_LOG_INFO("sample", "anim: phat '%s' x%.2f (%u clip trong pak)", apath, static_cast<double>(m_animSpeed),
                        static_cast<u32>(m_clips.size()));
        } else if (!m_clips.empty()) {
            playClip(0);
        }
    }
    const AABB b = m_renderer.sceneBounds(m_scene1); // hop cua zone (khong tinh NPC) -> camera khung theo zone
    m_rig.target = m_hasTargetOverride ? m_targetOverride : b.center();
    const f32 radius = length(b.extents());
    // zone: trong canh (gan tuong thanh), khong nhin tu ngoai; nhan vat (pak co clip): nhin tu ngoai
    m_rig.distance = radius * (m_distScale > 0.0f ? m_distScale : (m_clips.empty() ? 0.55f : 2.2f));
    if (m_hasEyeOverride) { // --eye: orbit = eye -> target (OrbitRig::eye(): toEye = (cos p sin y, sin p, cos p cos y))
        const float3 d = m_eyeOverride - m_rig.target;
        const f32 dist = length(d);
        if (dist > 1e-3f) {
            m_rig.distance = dist;
            m_rig.pitch = clamp(std::asin(d.y / dist), m_rig.minPitch, m_rig.maxPitch);
            m_rig.yaw = std::atan2(d.x, d.z);
            m_autoRotate = false; // --eye: giu dung goc da chi dinh, ke ca khi nap async. Space de xoay lai.
        }
    }
    m_near = max(0.1f, radius * 0.002f);
    m_rig.minDistance = m_near * 4.0f;
    // collision + navmesh cua zone; nguoi choi tai tam orbit, camera theo sau
    const bool zonePhysics = zi->physics;
    if (m_audio.isInitialized() && !zi->audio) {
        TE_LOG_INFO("sample", "audio: zone '%s' khong co bank 'audio/%s' (cook voi --audio)", sceneName, sceneName);
    }
    if (m_script.isInitialized()) {
        // module trong pak (cook --script, ten "scripts/viewer") + file nguon ngoai (--script, hot-reload)
        static const char* const kDefaultModules[] = {"scripts/viewer", "scripts/combat"}; // combat: ky nang + VFX theo su kien te.net/te.combat
        const char* const* modules = m_scriptModules ? m_scriptModules : kDefaultModules;
        const u32 moduleCount = m_scriptModules ? m_scriptModuleCount : 2u;
        for (u32 mi = 0; mi < moduleCount; ++mi) {
            const char* modName = modules[mi];
            const resource::AssetId sid = resource::makeAssetId(modName);
            Vector<u8> blob{systemAllocator(), MemTag::Script};
            if (m_res.hasAsset(sid) && m_res.loadBlob(sid, blob, resource::AssetType::Script)) {
                if (!m_script.loadModuleBlob(blob.span()).isValid()) {
                    TE_LOG_WARN("sample", "script: '%s' loi: %s", modName, m_script.lastError());
                }
            }
        }
        if (m_scriptPath && !m_script.watchSource("viewer_src", m_scriptPath).isValid()) {
            TE_LOG_WARN("sample", "script: '%s' loi: %s", m_scriptPath, m_script.lastError());
        }
    }
    if (m_actorName && zonePhysics) loadCharacter();
    if (m_playerPrefab && m_playerPrefab[0] && zonePhysics) {
        char ppath[256];
        std::snprintf(ppath, sizeof(ppath), "scenes/%s", m_playerPrefab);
        const resource::AssetId pid = resource::makeAssetId(ppath);
        if (!m_res.hasAsset(pid) && m_useManifest) m_res.mountScenePaks(pid);
        if (m_res.hasAsset(pid)) {
            world::CharacterDesc cd;
            cd.prefab = m_playerPrefab;
            cd.player = true;
            m_player = m_world.createCharacter("player", cd, m_rig.target, m_rig.yaw + kPi);
            if (world::valid(m_player)) {
                if (m_definition && pid == m_actor.driver) {
                    auto& reg = m_world.registry();
                    m_actorReady = m_equipment.init(m_renderer, m_res, reg.get<world::SceneInstance>(m_player).handle);
                    reg.get<world::Locomotion>(m_player).controlled = m_actorReady;
                    m_controller.playbackRate = m_animSpeed;
                    for (u32 i = 0; i < m_actor.count; ++i) {
                        const auto& it = m_actor.items[i];
                        if (it.initial) m_equipment.equip(it.slot, it.part);
                    }
                }
                m_autoRotate = false;
                if (m_distScale <= 0.0f) m_rig.distance = 7.0f;
                m_rig.pitch = 0.3f;
                if (m_syncLoad) m_renderer.waitScene();
            }
        } else {
            TE_LOG_WARN("sample", "nguoi choi: khong co '%s' trong pak (--no-player de tat)", ppath);
        }
    }
    if (m_serverHost && m_serverHost[0]) initNet();
    if (m_remoteHost && m_remotePort) { // device remote toi editor (roadmap 64)
        const platform::DeviceInfo di = platform::queryDeviceInfo();
        if (m_remote.connect(m_remoteHost, m_remotePort, m_remoteName, di.platformName)) {
            TE_LOG_INFO("sample", "remote: noi editor %s:%u (ten '%s')", m_remoteHost, m_remotePort, m_remoteName);
        }
    }
    world::CameraComponent cc;
    cc.fovYRad = radians(m_fovDeg);
    cc.nearZ = m_near;
    m_camera = m_world.createCamera("camera", cc);
    m_world.registry().get<world::LocalTransform>(m_camera) = m_rig.transform();
    m_world.update(0.0f);
    if (m_ui.isInitialized()) {
        // font "fonts/default" + man hinh "ui/viewer" (samples/10_scene_viewer/ui, cook --ui/--font); script dieu khien qua te.ui
        if (!m_ui.loadFontAsset("fonts/default").isValid()) {
            TE_LOG_INFO("sample", "ui: khong co 'fonts/default' (cook voi --font) -> UI khong co chu");
        }
        if (m_res.hasAsset(resource::makeAssetId(m_uiScreenName))) {
            m_uiScreen = m_ui.openAsset(m_uiScreenName);
            if (m_uiScreen.isValid()) m_ui.set(m_uiScreen, "hud.zone", sceneName);
        } else {
            TE_LOG_INFO("sample", "ui: khong co man hinh '%s' (cook voi --ui samples/10_scene_viewer/ui)", m_uiScreenName);
        }
    }
    std::snprintf(m_zoneName, sizeof(m_zoneName), "%s", sceneName);
    if (m_script.isInitialized()) m_script.emit("zone", static_cast<f64>(m_uiScreen.value)); // sau khi co nguoi choi + camera + UI
    TE_LOG_INFO("sample", "scene bounds (%.1f %.1f %.1f)-(%.1f %.1f %.1f), radius %.1f",
                static_cast<double>(b.min.x), static_cast<double>(b.min.y), static_cast<double>(b.min.z),
                static_cast<double>(b.max.x), static_cast<double>(b.max.y), static_cast<double>(b.max.z),
                static_cast<double>(radius));
    return true;
}

// Cung bang hanh dong cho desktop (phim/chuot) va Android (cu chi cham); nguon khong co trong frame thi bo qua.
void ViewerApp::bindInput() {
    using platform::KeyCode;
    using world::InputSource;
    m_input.clear();
    m_input.bindMouseAxis(OrbitX, InputSource::MouseX, -0.005f, 0); // keo chuot trai
    m_input.bindMouseAxis(OrbitY, InputSource::MouseY, 0.005f, 0);
    m_input.bindMouseAxis(Zoom, InputSource::MouseWheel, 1.0f);
    m_input.bindKey(Zoom, KeyCode::Q, -0.3f);
    m_input.bindKey(Zoom, KeyCode::E, 0.3f);
    m_input.bindKeyAxis(PanForward, KeyCode::S, KeyCode::W);
    m_input.bindKeyAxis(PanRight, KeyCode::A, KeyCode::D);
    m_input.bindKey(ToggleAutoRotate, KeyCode::Space);
    m_input.bindKey(ToggleWalk, KeyCode::F1);
    m_input.bindKey(NextAnim, KeyCode::F2);
    m_input.bindKey(CycleDebugView, KeyCode::F3);
    m_input.bindKey(ToggleHud, KeyCode::F4);
    m_input.bindKey(ToggleShapes, KeyCode::F5);
    m_input.bindKey(CycleTarget, KeyCode::Tab); // --server: Tab doi muc tieu, 1/2/3 cast ky nang
    m_input.bindKey(Skill1, KeyCode::Num1);
    m_input.bindKey(Skill2, KeyCode::Num2);
    m_input.bindKey(Skill3, KeyCode::Num3);
    m_input.bindKey(NextClothes, KeyCode::F6);
    m_input.bindKey(NextHair, KeyCode::F7);
    m_input.bindKey(NextWeapon, KeyCode::F8);
    m_input.bindKey(NextAction, KeyCode::F9);
    m_input.bindTouch(OrbitX, InputSource::TouchDragX, -5.0f); // keo het chieu ngang ~ 290 do
    m_input.bindTouch(OrbitY, InputSource::TouchDragY, 3.0f);
    m_input.bindTouch(Zoom, InputSource::TouchPinch, 10.0f);      // pinch 10% ~ 1 nac lan chuot
    m_input.bindTouch(PanForward, InputSource::TouchPanY, -25.0f); // 2 ngon keo nua man hinh = 25% khoang cach
    m_input.bindTouch(PanRight, InputSource::TouchPanX, 25.0f);
    m_input.bindTouch(ToggleAutoRotate, InputSource::TouchTap);
    m_input.bindTouch(ToggleWalk, InputSource::TouchDoubleTap);
    m_input.bindMouseClick(Click, 0, 6.0f); // click khong keo = di toi (co nguoi choi)
    m_input.bindTouch(Click, InputSource::TouchTap);
}

bool ViewerApp::pickGroundScreen(f32 px, f32 py, u32 width, u32 height, float3& hit) const {
    if (!world::valid(m_camera) || !m_world.registry().valid(m_camera)) return false;
    const world::WorldTransform& cw = m_world.registry().get<world::WorldTransform>(m_camera);
    const world::CameraComponent& cc = m_world.registry().get<world::CameraComponent>(m_camera);
    const f32 w = static_cast<f32>(width ? width : 1u), h = static_cast<f32>(height ? height : 1u);
    const f32 ndcX = px / w * 2.0f - 1.0f, ndcY = 1.0f - py / h * 2.0f;
    const f32 th = te::tan(cc.fovYRad * 0.5f);
    const float3 dir = normalize(cw.forward() + cw.right() * (ndcX * th * w / h) + cw.up() * (ndcY * th));
    const bool hasPlayer = world::valid(m_player) && m_world.registry().valid(m_player);
    const f32 planeY = hasPlayer ? m_world.registry().get<world::LocalTransform>(m_player).position.y : m_rig.target.y;
    return m_world.pickGround(cw.position(), dir, 2000.0f, hit, planeY);
}

void ViewerApp::focusCamera(float3 target) {
    m_rig.target = target;
    m_autoRotate = false;
}

bool ViewerApp::gotoPosition(float3 p) {
    if (!world::valid(m_player) || !m_world.registry().valid(m_player)) return false;
    return m_world.moveTo(m_player, p);
}

bool ViewerApp::runScriptFile(const char* path) {
    if (!m_script.isInitialized() || !path || !path[0]) return false;
    const char* stem = std::strrchr(path, '/');
    const char* stem2 = std::strrchr(path, '\\');
    if (stem2 && (!stem || stem2 > stem)) stem = stem2;
    char name[96];
    std::snprintf(name, sizeof(name), "file:%s", stem ? stem + 1 : path);
    if (!m_script.watchSource(name, path).isValid()) {
        TE_LOG_WARN("sample", "script: '%s' loi: %s", path, m_script.lastError());
        return false;
    }
    return true;
}

bool ViewerApp::clickToMove(f32 px, f32 py, u32 width, u32 height) {
    if (!world::valid(m_player) || !m_world.registry().valid(m_player)) return false;
    const float3 playerPos = m_world.registry().get<world::LocalTransform>(m_player).position;
    float3 hit;
    if (!pickGroundScreen(px, py, width, height, hit)) {
        TE_LOG_INFO("sample", "click (%.0f, %.0f): khong trung dat", static_cast<f64>(px), static_cast<f64>(py));
        return false;
    }
    const bool ok = m_world.moveTo(m_player, hit);
    const world::NavAgent& ag = m_world.registry().get<world::NavAgent>(m_player);
    TE_LOG_INFO("sample", "click (%.0f, %.0f) -> dat (%.1f, %.1f, %.1f): %s (%u diem, cach %.1f m)", static_cast<f64>(px),
                static_cast<f64>(py), static_cast<f64>(hit.x), static_cast<f64>(hit.y), static_cast<f64>(hit.z),
                ok ? "di" : "khong co duong", ag.count, static_cast<f64>(length(hit - playerPos)));
    return ok;
}

void ViewerApp::playClip(u32 index) {
    if (m_clips.empty()) {
        return;
    }
    m_clipCursor = index % static_cast<u32>(m_clips.size());
    const resource::AssetId id = m_clips[m_clipCursor];
    m_renderer.playAnimation(m_scene1, id, true, m_animSpeed);
    const char* path = "?";
    m_res.forEachAsset([&](const resource::AssetInfo& a) {
        if (a.id == id) path = a.path;
    });
    TE_LOG_INFO("sample", "anim: phat '%s' x%.2f (clip %u/%u, F2 doi)", path, static_cast<double>(m_animSpeed),
                m_clipCursor + 1, static_cast<u32>(m_clips.size()));
}

// Am thanh cua node VFX: clip nap 1 lan theo AssetId (cache), phat spatial tai vi tri hat.
void ViewerApp::vfxSoundThunk(const vfx::VfxSoundEvent& e, void* user) { static_cast<ViewerApp*>(user)->vfxSound(e); }
void ViewerApp::vfxSound(const vfx::VfxSoundEvent& e) {
    if (!m_audio.isInitialized() || e.clip == resource::kInvalidAssetId) return;
    audio::ClipHandle clip;
    bool found = false;
    for (const VfxClip& c : m_vfxClips) {
        if (c.id == e.clip) {
            clip = c.clip;
            found = true;
            break;
        }
    }
    if (!found) {
        Vector<u8> blob;
        if (m_res.hasAsset(e.clip) && m_res.loadBlob(e.clip, blob, resource::AssetType::AudioClip)) clip = m_audio.loadClip(blob.span(), "vfx");
        else TE_LOG_WARN("sample", "vfx: clip am thanh %016llx khong co trong pak", static_cast<unsigned long long>(e.clip));
        m_vfxClips.pushBack(VfxClip{e.clip, clip}); // ghi nho ca that bai (khong warn lai)
    }
    if (!m_audio.clipValid(clip)) return;
    audio::PlayDesc pd;
    pd.volume = e.volume;
    pd.pitch = e.pitch;
    pd.spatial = true;
    pd.position = e.position;
    pd.priority = 100;
    m_audio.play(clip, pd);
}

void ViewerApp::shutdown() {
    if (!m_dev) {
        return;
    }
    soakReport();
    m_dev->waitIdle();
    m_script.shutdown(); // truoc world/audio/ui: script dang giu con tro
    m_remote.disconnect();
    m_combat.shutdown();
    m_mmo.shutdown();    // despawn entity mang (can world con song)
    m_net.shutdown();
    m_vfx.shutdown();
    m_ui.shutdown();
    m_equipment.shutdown();
    m_actorReady = false;
    m_world.shutdown(); // go NPC + scene entity khoi renderer (+ dung am thanh zone)
    if (m_audio.isInitialized())
        for (const VfxClip& c : m_vfxClips) m_audio.unloadClip(c.clip);
    m_vfxClips.clear();
    m_audio.shutdown();
    m_debug.shutdown();
    m_renderer.shutdown();
    if (m_depth.isValid()) {
        m_dev->destroyTexture(m_depth);
    }
    if (m_msaaColor.isValid()) {
        m_dev->destroyTexture(m_msaaColor);
    }
    if (m_sceneColor.isValid()) {
        m_dev->destroyTexture(m_sceneColor);
    }
    m_blit.shutdown();
    clearGradeLuts();
    m_res.shutdown();
    m_jobs.shutdown();
    m_dev = nullptr;
}

void ViewerApp::ensureTargets(u32 swW, u32 swH, u32 logicalW, u32 logicalH) {
    const u32 samples = renderer::SceneRenderer::msaaSampleCount(m_dev->caps()); // r.msaa kep theo GPU
    // vfx half-res doc depth sau pass (chi khi khong MSAA: depth MSAA khong sample duoc)
    const bool sampled = samples == 1 && m_vfx.isInitialized() && m_vfx.wantsSampledDepth();
    // Render scale (r.renderScale, tier Low 0.7): scene ve vao texture logic x scale (khong pre-rotation), ScreenBlit phong
    // len swapchain; scale 1: ve thang vao swapchain (kich thuoc vat ly, co pre-rotation).
    const f32 scale = m_blit.isInitialized() ? renderer::ScreenBlit::renderScale(logicalW, logicalH) : 1.0f;
    // bloom (r.bloom, tier Mid/High): scene ve offscreen ke ca scale 1 de qua pass post (bright 1/4 + ghep + vignette)
    const bool bloom = m_blit.isInitialized() && m_blit.postAvailable() && renderer::ScreenBlit::bloomEnabled();
    const bool offscreen = scale < 0.999f || bloom;
    const u32 w = offscreen ? renderer::ScreenBlit::scaled(logicalW, scale) : swW;
    const u32 h = offscreen ? renderer::ScreenBlit::scaled(logicalH, scale) : swH;
    if (m_depth.isValid() && m_depthW == w && m_depthH == h && m_depthSampled == sampled && m_samples == samples &&
        m_sceneColor.isValid() == offscreen) {
        return;
    }
    if (m_depth.isValid() || m_msaaColor.isValid() || m_sceneColor.isValid()) {
        m_dev->waitIdle();
    }
    if (m_depth.isValid()) {
        m_dev->destroyTexture(m_depth);
        m_depth = TextureHandle{};
    }
    if (m_msaaColor.isValid()) {
        m_dev->destroyTexture(m_msaaColor);
        m_msaaColor = TextureHandle{};
    }
    if (m_sceneColor.isValid()) {
        m_dev->destroyTexture(m_sceneColor);
        m_sceneColor = TextureHandle{};
    }
    m_depthSampled = sampled;
    m_samples = samples;
    m_scale = offscreen ? scale : 1.0f;
    m_sceneW = w;
    m_sceneH = h;
    if (offscreen) {
        TextureDesc sc;
        sc.format = m_dev->caps().swapchainFormat;
        sc.width = w;
        sc.height = h;
        sc.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
        sc.debugName = "scene_color";
        m_sceneColor = m_dev->createTexture(sc);
        if (!m_sceneColor.isValid()) {
            TE_LOG_WARN("sample", "khong tao duoc scene color %ux%u -> render scale 1", w, h);
            m_scale = 1.0f;
            m_sceneW = swW;
            m_sceneH = swH;
        }
    }
    TextureDesc dd;
    dd.format = Format::D32_FLOAT;
    dd.width = m_sceneW;
    dd.height = m_sceneH;
    dd.sampleCount = samples;
    dd.usage = sampled ? (TextureUsage::DepthStencil | TextureUsage::Sampled) : (TextureUsage::DepthStencil | TextureUsage::Transient);
    dd.debugName = "depth";
    m_depth = m_dev->createTexture(dd);
    if (samples > 1) {
        TextureDesc cd;
        cd.format = m_dev->caps().swapchainFormat;
        cd.width = m_sceneW;
        cd.height = m_sceneH;
        cd.sampleCount = samples;
        cd.usage = TextureUsage::RenderTarget | TextureUsage::Transient; // resolve ra swapchain, khong giu (memoryless tren TBDR)
        cd.debugName = "color_msaa";
        m_msaaColor = m_dev->createTexture(cd);
        if (!m_msaaColor.isValid()) {
            TE_LOG_WARN("sample", "khong tao duoc color MSAA %ux -> tat MSAA", samples);
            m_samples = 1;
            m_dev->destroyTexture(m_depth);
            dd.sampleCount = 1;
            m_depth = m_dev->createTexture(dd);
        }
    }
    m_depthW = w;
    m_depthH = h;
}

void ViewerApp::soakSample() {
    const renderer::SceneRenderStats& s = m_renderer.stats();
    const u64 rss = platform::queryProcessResidentBytes();
    const u64 mem = static_cast<u64>(memStats().totalBytes.load() < 0 ? 0 : memStats().totalBytes.load());
    const u64 gpu = s.gpuVertexBytes + s.gpuIndexBytes + s.gpuTextureBytes;
    if (m_soakSamples == 0) {
        m_soakRssFirst = rss;
        m_soakMemFirst = mem;
    }
    ++m_soakSamples;
    if (rss > m_soakRssMax) m_soakRssMax = rss;
    if (gpu > m_soakGpuMax) m_soakGpuMax = gpu;
    TE_LOG_INFO("sample",
                "soak frame %u | RSS %.1f MB (dau %.1f, max %.1f) | heap te %.1f MB (dau %.1f) | GPU %.1f MB (0 ref %.1f, xoa %u, "
                "max %.1f) | cell chi tiet %u/%u (cat %u) | scene %u, load %u/%u | skin %u | %.2f ms/frame",
                m_frame, static_cast<double>(rss) / 1e6, static_cast<double>(m_soakRssFirst) / 1e6,
                static_cast<double>(m_soakRssMax) / 1e6, static_cast<double>(mem) / 1e6, static_cast<double>(m_soakMemFirst) / 1e6,
                static_cast<double>(gpu) / 1e6, static_cast<double>(s.gpuUnusedBytes) / 1e6, s.evictions,
                static_cast<double>(m_soakGpuMax) / 1e6, s.cellsDetail, s.cells, s.cellsBudgetCut, s.scenes, s.loadDone, s.loadTotal,
                s.skins, static_cast<double>(m_frameMsSmooth));
}

void ViewerApp::soakReport() const {
    if (!m_soak || m_soakSamples == 0) return;
    const u64 rss = platform::queryProcessResidentBytes();
    const i64 mem = memStats().totalBytes.load();
    TE_LOG_INFO("sample", "soak xong: %u frame, %u mau | RSS %.1f -> %.1f MB (max %.1f, tang %.1f) | heap te %.1f -> %.1f MB | GPU max %.1f MB",
                m_frame, m_soakSamples, static_cast<double>(m_soakRssFirst) / 1e6, static_cast<double>(rss) / 1e6,
                static_cast<double>(m_soakRssMax) / 1e6, static_cast<double>(rss) / 1e6 - static_cast<double>(m_soakRssFirst) / 1e6,
                static_cast<double>(m_soakMemFirst) / 1e6, static_cast<double>(mem < 0 ? 0 : mem) / 1e6,
                static_cast<double>(m_soakGpuMax) / 1e6);
}

void ViewerApp::render(u32 width, u32 height, f32 dt, f32 timeSec, const ViewerFrameInput& in) {
    u32 sw = 0, sh = 0;
    m_dev->swapchainSize(sw, sh);
    ensureTargets(sw ? sw : width, sh ? sh : height, width, height);
    m_res.update(dt); // go pak hoan + poll hot-reload
    if (m_renderer.stats().hotAssets != m_hotLogged) {
        m_hotLogged = m_renderer.stats().hotAssets;
        const renderer::SceneRenderStats& s = m_renderer.stats();
        TE_LOG_INFO("sample", "hot-reload: %u asset doi, %u scene nap lai, %u muc cache bo; pak mo lai %u lan",
                    s.hotAssets, s.hotScenes, s.hotEvictions, m_res.stats().hotReloads);
        m_readyLogged = false; // log lai "san sang sau N frame"
        m_framesSinceRequest = 0;
        m_loadSw.reset();
    }

    // o nhap UI dang focus: chu/Backspace/Enter/Esc di vao UI, phim cua scene (WASD, Tab, 1-3...) bi chan
    const platform::InputState* keys = in.keys;
    platform::InputState keysNoKeyboard;
    if (keys && m_ui.isInitialized() && m_ui.focused()) {
        if (keys->text[0]) m_ui.textInput(keys->text);
        if (keys->keyPressed[static_cast<usize>(platform::KeyCode::Backspace)]) m_ui.key(ui::UiKey::Backspace);
        if (keys->keyPressed[static_cast<usize>(platform::KeyCode::Enter)]) m_ui.key(ui::UiKey::Enter);
        if (keys->keyPressed[static_cast<usize>(platform::KeyCode::Escape)]) m_ui.key(ui::UiKey::Escape);
        keysNoKeyboard = *keys;
        std::memset(keysNoKeyboard.keyDown, 0, sizeof(keysNoKeyboard.keyDown));
        std::memset(keysNoKeyboard.keyPressed, 0, sizeof(keysNoKeyboard.keyPressed));
        keys = &keysNoKeyboard;
    }
    // input tho -> hanh dong -> OrbitRig -> LocalTransform camera entity -> world update -> SceneCamera
    m_input.update(keys, in.touch, static_cast<f32>(width), static_cast<f32>(height));
    const f32 frameMs = dt * 1000.0f;
    m_frameMsSmooth = m_frameMsSmooth <= 0.0f ? frameMs : m_frameMsSmooth * 0.95f + frameMs * 0.05f;
    ++m_frame;
    // UI nhan con tro truoc (chuot trai / ngon cham dau); khi UI giu con tro thi bo qua click/tap cua scene
    bool uiCaptured = false;
    if (m_ui.isInitialized()) {
        if (in.keys) {
            uiCaptured = m_ui.pointer(in.keys->mouseX, in.keys->mouseY, in.keys->mouseDown[0]);
            if (in.keys->wheel != 0.0f) m_ui.wheel(in.keys->mouseX, in.keys->mouseY, in.keys->wheel);
        }
        for (const platform::TouchEvent& ev : in.touchEvents) { // chi ngon dau tien la con tro UI
            if (m_uiPointerId < 0) {
                if (ev.phase != platform::TouchPhase::Down) continue;
                m_uiPointerId = ev.id;
            } else if (ev.id != m_uiPointerId) {
                continue;
            }
            const bool down = ev.phase == platform::TouchPhase::Down || ev.phase == platform::TouchPhase::Move;
            uiCaptured = m_ui.pointer(ev.x, ev.y, down) || uiCaptured;
            if (!down) m_uiPointerId = -1;
        }
        if (m_input.pressed(Click) && m_ui.hitTest(m_input.state(Click).x, m_input.state(Click).y)) uiCaptured = true;
    }
    const bool hasPlayer = world::valid(m_player) && m_world.registry().valid(m_player);
    if (uiCaptured) {
        // UI da xu ly
    } else if (m_input.pressed(Click) && m_clickHook && m_clickHook(m_clickUser, m_input.state(Click).x, m_input.state(Click).y)) {
        // editor da dung click (dat object)
    } else if (hasPlayer && m_input.pressed(Click)) {
        clickToMove(m_input.state(Click).x, m_input.state(Click).y, width, height);
    } else if (m_input.pressed(ToggleAutoRotate)) {
        m_autoRotate = !m_autoRotate;
    }
    if (hasPlayer && m_hasGoto && m_frame == 10) {
        const bool ok = m_world.moveTo(m_player, m_goto);
        TE_LOG_INFO("sample", "goto (%.1f, %.1f, %.1f): %s (%u diem)", static_cast<f64>(m_goto.x), static_cast<f64>(m_goto.y),
                    static_cast<f64>(m_goto.z), ok ? "di" : "khong co duong",
                    m_world.registry().get<world::NavAgent>(m_player).count);
    }
    if (m_input.pressed(NextAnim)) {
        playClip(m_clipCursor + 1);
    }
    if (m_input.pressed(CycleDebugView)) {
        CVar* cv = CVarRegistry::find("r.debugView");
        if (cv) {
            cv->setInt((cv->asInt() + 1) % 9);
            TE_LOG_INFO("sample", "debug view %d (%s)", cv->asInt(), debugViewName(cv->asInt()));
        }
    }
    if (m_input.pressed(ToggleHud)) m_hud = !m_hud;
    if (m_combat.isInitialized() && hasPlayer) {
        const u64 nowMs = net::nowMs();
        const float3 pp = m_world.registry().get<world::LocalTransform>(m_player).position;
        if (m_input.pressed(CycleTarget)) m_combat.cycleTarget(pp, 40.0f);
        if (m_input.pressed(Skill1)) m_combat.cast(1, nowMs);
        if (m_input.pressed(Skill2)) m_combat.cast(2, nowMs);
        if (m_input.pressed(Skill3)) m_combat.cast(3, nowMs);
    }
    if (m_input.pressed(ToggleShapes)) m_debugShapes = !m_debugShapes;
    if (m_input.pressed(ToggleWalk) || in.startWalk) {
        m_rig.walk = !m_rig.walk;
        if (m_rig.walk) { // tam mat ~ giua chieu cao canh (chua co raycast dia hinh; Q/E chinh do cao qua zoom)
            m_rig.target.y = m_renderer.sceneBounds().center().y + 2.0f;
            m_rig.pitch = 0.0f;
        }
    }
    if (m_soak && !m_rig.walk && !hasPlayer) {
        // Soak: target chay vong tron quanh tam zone de di qua nhieu cell (nap chi tiet / tha ve LRU / evict)
        const AABB zb = m_renderer.sceneBounds();
        const float3 ext = zb.max - zb.min;
        const f32 radius = 0.3f * (ext.x < ext.z ? ext.x : ext.z);
        if (radius > 1.0f) {
            m_soakAngle += dt * 6.0f / radius; // ~6 m/s
            const float3 c = zb.center();
            m_rig.target = float3(c.x + radius * cosf(m_soakAngle), m_rig.target.y, c.z + radius * sinf(m_soakAngle));
        }
    }
    if (m_autoRotate && !m_rig.walk) {
        m_rig.yaw += dt * 0.15f;
    }
    m_rig.rotate(m_input.axis(OrbitX), m_input.axis(OrbitY));
    m_rig.zoom(m_input.axis(Zoom));
    m_rig.pan(m_input.axis(PanForward) * m_rig.distance * 0.02f, m_input.axis(PanRight) * m_rig.distance * 0.02f);
    if (m_ui.isInitialized()) m_ui.update(dt, width, height); // truoc script: su kien tap cua frame nay toi hook ui:*
    if (m_script.isInitialized()) m_script.update(dt); // hook "update" truoc world: lenh di chuyen ap dung frame nay
    if (hasPlayer && m_actorReady) updateCharacter(dt);
    m_world.update(dt);
    if (m_net.isInitialized()) updateNet(dt); // sau world: gui vi tri du doan cua frame nay, dat entity tu xa
    if (m_remote.enabled()) updateRemote(dt);
    if (m_placementsPath && !m_placementsDone && m_renderer.isSceneReady()) loadPlacements();
    if (hasPlayer && !m_rig.walk) { // camera theo nguoi choi (sau khi world di chuyen)
        m_rig.target = m_world.registry().get<world::LocalTransform>(m_player).position + float3(0.0f, 1.5f, 0.0f);
    }
    world::setLocal(m_world.registry(), m_camera, m_rig.transform());
    world::updateTransforms(m_world.registry()); // camera entity: transform ngay frame nay (camera theo nguoi choi, nguoi nghe)
    if (m_audio.isInitialized()) {
        const world::WorldTransform& lw = m_world.registry().get<world::WorldTransform>(m_camera);
        m_world.updateAudio(lw.position(), lw.forward(), lw.up());
        m_audio.update(dt);
    }
    renderer::SceneCamera cam;
    const f32 aspect = static_cast<f32>(width) / static_cast<f32>(height ? height : 1u);
    m_world.buildSceneCamera(m_camera, aspect, cam);
    m_lastCam = cam;
    updateWeatherFx(cam);
    if (m_vfx.isInitialized()) m_vfx.update(dt, cam, width, height); // sim + cull + fill (sau world: vi tri moi)

    const bool offscreen = m_sceneColor.isValid();
    const float4x4 preRot = surfaceRotationMatrix(m_dev->surfaceTransform());
    renderer::SceneRenderTarget rt; // pass scene: swapchain, hoac scene_color (render scale) khong xoay
    rt.color = offscreen ? m_sceneColor : m_dev->swapchainTexture();
    rt.depth = m_depth;
    rt.msaaColor = m_msaaColor;
    rt.sampleCount = m_samples;
    rt.width = offscreen ? m_sceneW : width;
    rt.height = offscreen ? m_sceneH : height;
    rt.preRotation = offscreen ? float4x4::identity() : preRot;
    if (m_vfx.isInitialized()) m_vfx.prepare(rt); // full-res: overlay trong pass chinh; half-res: giu depth
    m_light = m_renderer.defaultLighting();
    if (m_hasEnv) {
        if (m_hourSpeed != 0.0f) m_envInput.hour = std::fmod(m_envInput.hour + dt * m_hourSpeed + 24.0f, 24.0f);
        renderer::ZoneEnvInput ei = m_envInput;
        ei.qualityTier = static_cast<u32>(renderer::appliedQualityTier());
        ei.focusDistance = m_rig.distance;
        ei.sceneSpan = m_scene1.isValid() ? length(m_renderer.sceneBounds(m_scene1).size()) : 100.0f;
        renderer::evalZoneEnv(m_envBlob.span(), ei, m_light, &m_envResult);
    }
    m_renderer.render(rt, cam, m_light, timeSec);
    if (m_vfx.isInitialized()) m_vfx.render(rt); // half-res: pass hat 1/2 + ghep (full-res: khong lam gi)
    renderer::SceneRenderTarget screen = rt; // overlay (debug/UI) o do phan giai that, co pre-rotation
    if (offscreen) {
        CommandList* cmd = m_dev->beginCommandList();
        // post (lacduong post.js): bloom power = .34 + night*.72 khi r.bloom; vignette di kem; tat -> chi phong anh
        renderer::PostParams pp;
        const bool bloom = m_blit.postAvailable() && renderer::ScreenBlit::bloomEnabled();
        pp.bloomPower = bloom ? 0.34f + (m_hasEnv ? m_envResult.night : 0.0f) * 0.72f : 0.0f;
        pp.vignette = bloom ? 1.0f : 0.0f;
        if (bloom && m_hasEnv && m_envResult.lutA && m_envResult.lutB) {
            pp.lutA = gradeLut(cmd, m_envResult.lutA);
            pp.lutB = gradeLut(cmd, m_envResult.lutB);
            pp.lutBlend = m_envResult.t;
            pp.grade = m_envResult.cloud ? 0.08f : 0.19f;
        }
        if (bloom) m_blit.renderPost(cmd, m_sceneColor, m_sceneW, m_sceneH, m_dev->swapchainTexture(), width, height, preRot, pp);
        else m_blit.render(cmd, m_sceneColor, m_dev->swapchainTexture(), width, height, preRot);
        CommandList* lists[] = {cmd};
        m_dev->submit(Span<CommandList* const>(lists, 1));
        screen.color = m_dev->swapchainTexture();
        screen.msaaColor = TextureHandle{};
        screen.sampleCount = 1;
        screen.width = width;
        screen.height = height;
        screen.preRotation = preRot;
    }
    m_lastScreen = screen;
    m_lastW = width;
    m_lastH = height;
    markGpu(3); // xong vfx (+ blit)
    if (m_debug.isInitialized() && (m_hud || m_debugShapes)) {
        drawHud(width, height, dt);
        m_debug.render(screen, cam);
    }
    markGpu(4); // xong HUD/hinh debug
    if (m_ui.isInitialized()) m_ui.render(screen);
    markGpu(5); // xong UI = het frame
    sampleGpuTimes();
    if (m_frame % 60 == 0) {
        m_thermal = platform::queryThermalStatus();
        m_rssNow = platform::queryProcessResidentBytes();
    }
    {
        const f32 before = m_governor.stats().scale;
        const bool wasPressure = m_governor.stats().memoryPressure;
        if (m_governor.update(dt * 1000.0f, m_gpuTimed ? m_gpuTotalMs : 0.0f, m_rssNow, m_thermal)) {
            const renderer::GovernorStats& g = m_governor.stats();
            if (g.scale != before) {
                TE_LOG_INFO("sample", "governor: scale %.2f -> %.2f (%.1f ms trung binh, muc tieu %.1f, nhiet %s tran %.2f)",
                            static_cast<f64>(before), static_cast<f64>(g.scale), static_cast<f64>(g.msAvg),
                            static_cast<f64>(CVarRegistry::find("r.governorTargetMs")->asFloat()),
                            platform::thermalStatusName(g.thermal), static_cast<f64>(g.thermalCap));
            }
            if (g.memoryPressure != wasPressure) {
                TE_LOG_WARN("sample", "governor: ap luc bo nho %s (RSS %.0f MB) -> r.cellBudget %d, trim cache GPU",
                            g.memoryPressure ? "bat" : "tat", static_cast<f64>(m_rssNow) / 1e6,
                            CVarRegistry::find("r.cellBudget")->asInt());
                if (g.memoryPressure) m_renderer.trim(0);
            }
        }
    }
    ++m_framesSinceRequest;
    if (m_frame % 600 == 0) {
        crash::breadcrumb("frame %llu scale %.2f", static_cast<unsigned long long>(m_frame), static_cast<f64>(m_scale));
        const analytics::Field f[] = {analytics::fieldInt("frame", static_cast<i64>(m_frame)),
                                      analytics::fieldFloat("ms", static_cast<f64>(m_frameMsSmooth)),
                                      analytics::fieldFloat("gpu_ms", static_cast<f64>(m_gpuTotalMs)),
                                      analytics::fieldFloat("scale", static_cast<f64>(m_scale)),
                                      analytics::fieldFloat("dyn_scale", static_cast<f64>(m_governor.stats().scale)),
                                      analytics::fieldInt("rss_mb", static_cast<i64>(m_rssNow >> 20)),
                                      analytics::fieldInt("draws", m_renderer.stats().drawCalls)};
        analytics::emit("frame_stats", Span<const analytics::Field>(f, 7));
    }
    if (m_crashTest && m_frame == 30) {
        TE_LOG_WARN("sample", "--crash-test: ghi vao dia chi null de thu crash report");
        crash::breadcrumb("crash-test");
        volatile int* p = nullptr;
        *p = 1; // SIGSEGV / ACCESS_VIOLATION
    }
    if (m_soak && m_frame % 600 == 0) {
        soakSample();
    }
    updateZoneSwitch();
    if (m_scene2 && m_soak) { // soak: them zone phu o frame 600, go o 1200, lap lai (mount/unmount pak + cache)
        const u32 ph = m_frame % 1200;
        if (ph == 600 && !m_zone2.isValid()) {
            world::ZoneDesc zd;
            zd.name = m_scene2;
            zd.primary = false; // chi hinh hoc (NPC/vat ly/am thanh van cua zone chinh)
            m_zone2 = m_world.loadZone(zd);
            if (!m_zone2.isValid()) TE_LOG_ERROR("sample", "soak: khong nap duoc zone '%s'", m_scene2);
        } else if (ph == 0 && m_zone2.isValid()) {
            m_world.unloadZone(m_zone2);
            m_zone2 = world::ZoneHandle{};
        }
    } else if (m_scene2) { // demo chuyen canh: switchZone -> zone cu giu den khi zone moi san sang, roi go -> cache LRU
        if (m_framesSinceRequest == 60) {
            world::ZoneDesc zd;
            zd.name = m_scene2;
            zd.npcs = m_npc;
            zd.npcClipSpeed = m_animSpeed;
            zd.quests = &m_questSrc;
            zd.audio = m_audio.isInitialized();
            m_zone2 = m_world.switchZone(zd);
            TE_LOG_INFO("sample", "chuyen canh: nap zone '%s' (%s); pak mount %u, map %.1f MB, %u asset", m_scene2,
                        m_zone2.isValid() ? "ok" : "loi", m_res.paksMounted(),
                        static_cast<double>(m_res.stats().pakMappedBytes) / 1e6, m_res.stats().assetsRegistered);
            m_switchLogged = !m_zone2.isValid();
        } else if (!m_switchLogged && m_framesSinceRequest > 60 && !m_world.stats().zoneSwitching) {
            m_switchLogged = true;
            m_scene1 = m_zone2.isValid() ? m_world.zone(m_zone2)->scene : renderer::SceneHandle{};
            const renderer::SceneRenderStats& s = m_renderer.stats();
            TE_LOG_INFO("sample",
                        "chuyen canh xong sau %u frame: go zone dau -> cache %.1f MB (%.1f MB 0 ref), xoa %u muc, %u mesh "
                        "%u tex; pak mount %u, map %.1f MB, %u asset; zone %u",
                        m_framesSinceRequest - 60,
                        static_cast<double>(s.gpuVertexBytes + s.gpuIndexBytes + s.gpuTextureBytes) / 1e6,
                        static_cast<double>(s.gpuUnusedBytes) / 1e6, s.evictions, s.meshes, s.textures,
                        m_res.paksMounted(), static_cast<double>(m_res.stats().pakMappedBytes) / 1e6,
                        m_res.stats().assetsRegistered, m_world.zoneCount());
        }
    }
    if (!m_nearLogged && m_renderer.stats().loadNearReady) {
        m_nearLogged = true;
        TE_LOG_INFO("sample", "nap async: vat trong %.0f m quanh camera san sang sau %u frame, %.0f ms (uu tien %s)",
                    static_cast<double>(m_nearDistance), m_framesSinceRequest, m_renderer.stats().loadNearMs,
                    m_loadPriority ? "bat" : "tat");
    }
    if (!m_readyLogged && m_renderer.isSceneReady()) {
        m_readyLogged = true;
        const resource::ResourceStats& rs = m_res.stats();
        TE_LOG_INFO("sample",
                    "nap async: san sang sau %u frame, %.0f ms (renderer %.0f ms) | pak %s: copy %.1f MB, map %.1f MB, "
                    "doc nen %.1f MB -> %.1f MB | RSS %.1f -> %.1f MB",
                    m_framesSinceRequest, m_loadSw.elapsedMs(), m_renderer.stats().loadMs,
                    resource::pakOpenModeName(m_res.pakCount() ? m_res.pak(0).mode() : m_pakMode),
                    static_cast<double>(rs.pakResidentBytes) / 1e6, static_cast<double>(rs.pakMappedBytes) / 1e6,
                    static_cast<double>(rs.bytesCompressed) / 1e6, static_cast<double>(rs.bytesLoaded) / 1e6,
                    static_cast<double>(m_rssBefore) / 1e6,
                    static_cast<double>(platform::queryProcessResidentBytes()) / 1e6);
    }
}

void ViewerApp::markGpu(u32 index) {
    CommandList* cmd = m_dev->beginCommandList();
    cmd->writeTimestamp(index);
    CommandList* lists[] = {cmd};
    m_dev->submit(Span<CommandList* const>(lists, 1));
}

void ViewerApp::sampleGpuTimes() {
    u64 ns[rhi::kMaxGpuTimestamps] = {};
    const u32 n = m_dev->gpuTimestamps(Span<u64>(ns, rhi::kMaxGpuTimestamps));
    if (n < 6 || ns[0] == 0 || ns[5] == 0) {
        m_gpuTimed = false;
        return;
    }
    m_gpuTimed = true;
    f32 ms[5] = {};
    u64 prev = ns[0];
    for (u32 i = 0; i < 5; ++i) {
        const u64 cur = ns[i + 1] ? ns[i + 1] : prev;
        ms[i] = cur > prev ? static_cast<f32>(static_cast<f64>(cur - prev) / 1e6) : 0.0f;
        prev = cur;
    }
    const f32 total = ns[5] > ns[0] ? static_cast<f32>(static_cast<f64>(ns[5] - ns[0]) / 1e6) : 0.0f;
    for (u32 i = 0; i < 5; ++i) {
        m_gpuMs[i] = m_gpuMs[i] <= 0.0f ? ms[i] : m_gpuMs[i] * 0.9f + ms[i] * 0.1f;
    }
    m_gpuTotalMs = m_gpuTotalMs <= 0.0f ? total : m_gpuTotalMs * 0.9f + total * 0.1f;
}

// map-weather.js: neo hat tai lerp(camera, target, .45), scale theo be rong khung nhin.
void ViewerApp::updateWeatherFx(const renderer::SceneCamera& cam) {
    if (!m_vfx.isInitialized()) return;
    using renderer::ZoneWeather;
    const ZoneWeather weather = m_hasEnv ? m_envInput.weather : ZoneWeather::Clear;
    if (weather != m_fxWeather) {
        if (m_weatherFx.isValid()) m_vfx.stop(m_weatherFx, true);
        m_weatherFx = vfx::VfxInstance{};
        m_fxWeather = weather;
        m_weatherWarned = false;
    }
    if (weather == ZoneWeather::Clear || weather == ZoneWeather::Fog) return;
    const float3 anchor = lerp(cam.position, m_rig.target, 0.45f);
    const f32 dist = length(cam.position - m_rig.target);
    const f32 width = max(14.0f, dist * 1.14f);
    if (!m_weatherFx.isValid() || !m_vfx.alive(m_weatherFx)) {
        char path[32];
        std::snprintf(path, sizeof(path), "vfx/%s", weatherName(weather));
        m_weatherFx = m_vfx.spawnAsset(path, anchor);
        if (!m_weatherFx.isValid()) {
            if (!m_weatherWarned) TE_LOG_WARN("sample", "khong tao duoc %s (cook --vfx samples/10_scene_viewer/vfx)", path);
            m_weatherWarned = true;
            return;
        }
    }
    m_vfx.setTransform(m_weatherFx, anchor, 0.0f);
    m_vfx.setScale(m_weatherFx, clamp(width / 22.0f, 1.0f, 4.0f));
}

void ViewerApp::clearGradeLuts() {
    for (const GradeLut& lut : m_gradeLuts) {
        if (lut.texture.isValid()) m_dev->destroyTexture(lut.texture);
    }
    m_gradeLuts.clear();
}

TextureHandle ViewerApp::gradeLut(CommandList* cmd, resource::AssetId id) {
    for (const GradeLut& lut : m_gradeLuts) if (lut.id == id) return lut.texture;
    Vector<u8> blob;
    TextureHandle tex;
    if (m_res.loadBlob(id, blob, resource::AssetType::Texture)) {
        const auto view = resource::TextureView::parse(blob.span());
        if (view.valid() && view.header->width == 1024 && view.header->height == 32 &&
            view.header->format == static_cast<u8>(Format::RGBA8_UNORM) && view.mip(0).size() == 1024 * 32 * 4) {
            TextureDesc td;
            td.width = 1024;
            td.height = 32;
            td.format = Format::RGBA8_UNORM;
            td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
            td.debugName = "zone_grade";
            tex = m_dev->createTexture(td);
            if (tex.isValid()) {
                BufferDesc bd;
                bd.size = view.mip(0).size();
                bd.usage = BufferUsage::TransferSrc;
                bd.memory = MemoryUsage::CpuToGpu;
                const BufferHandle staging = m_dev->createBuffer(bd, view.mip(0));
                if (staging.isValid()) {
                    cmd->copyBufferToTexture(staging, 0, tex, 0, 0);
                    m_dev->destroyBuffer(staging);
                } else {
                    m_dev->destroyTexture(tex);
                    tex = TextureHandle{};
                }
            }
        }
    }
    if (!tex.isValid()) TE_LOG_WARN("sample", "khong nap duoc LUT %016llx", static_cast<unsigned long long>(id));
    m_gradeLuts.pushBack(GradeLut{id, tex});
    return tex;
}

void ViewerApp::refreshEnvironment() {
    clearGradeLuts();
    m_hasEnv = false;
    m_envBlob.clear();
    if (!m_scene1.isValid()) return;
    const resource::AssetId envId = m_renderer.sceneEnvironment(m_scene1);
    if (envId == resource::kInvalidAssetId) return;
    if (!m_res.hasAsset(envId) && m_useManifest) m_res.mountScenePaks(envId);
    if (!m_res.hasAsset(envId) || !m_res.loadBlob(envId, m_envBlob, resource::AssetType::ZoneEnv)) {
        TE_LOG_WARN("sample", "env: scene co ZoneEnv %016llx nhung khong nap duoc -> anh sang mac dinh",
                    static_cast<unsigned long long>(envId));
        return;
    }
    renderer::SceneLighting probe = m_renderer.defaultLighting();
    m_hasEnv = renderer::evalZoneEnv(m_envBlob.span(), m_envInput, probe, &m_envResult);
    TE_LOG_INFO("sample", "env: zone '%s' co ZoneEnv (%u byte) -> che do env %s, gio %.1f, profile %u->%u", m_zoneName,
                static_cast<u32>(m_envBlob.size()), m_hasEnv ? "bat" : "loi", static_cast<f64>(m_envInput.hour), m_envResult.slotA,
                m_envResult.slotB);
}

void ViewerApp::drawHud(u32 width, u32 height, f32 dt) {
    using renderer::DebugDraw;
    const bool hasPlayer = world::valid(m_player) && m_world.registry().valid(m_player);
    if (m_combat.isInitialized()) drawCombat(width, height, dt);
    if (m_debugShapes && hasPlayer) {
        const float3 p = m_world.registry().get<world::LocalTransform>(m_player).position;
        const world::CharacterBody& body = m_world.registry().get<world::CharacterBody>(m_player);
        const world::NavAgent& ag = m_world.registry().get<world::NavAgent>(m_player);
        m_debug.capsule(p, body.radius, body.height, DebugDraw::rgba(80, 255, 120));
        if (ag.moving()) {
            float3 pts[world::NavAgent::kMaxWaypoints + 1];
            u32 n = 0;
            pts[n++] = p;
            for (u32 i = ag.cursor; i < ag.count && n < world::NavAgent::kMaxWaypoints + 1; ++i) {
                pts[n++] = ag.waypoints[i];
            }
            m_debug.path(Span<const float3>(pts, n), DebugDraw::rgba(255, 220, 60));
        }
    }
    if (!m_hud) {
        return;
    }
    const renderer::SceneRenderStats& s = m_renderer.stats();
    const f32 scale = height >= 1000 ? 2.0f : 1.0f; // Android 1080p: chu to gap doi
    const f32 lh = DebugDraw::lineHeight(scale) + 2.0f * scale;
    const f32 x = 8.0f * scale;
    f32 y = 8.0f * scale;
    const u32 white = DebugDraw::rgba(255, 255, 255), yellow = DebugDraw::rgba(255, 230, 120),
              grey = DebugDraw::rgba(200, 200, 200);
    char lines[16][256]; // toi da 14 dong hien tai (TE_ASSERT ben duoi)
    u32 n = 0;
    const CVar* dv = CVarRegistry::find("r.debugView");
    std::snprintf(lines[n++], sizeof(lines[0]), "TEngine | %s %s | %.1f ms (%.0f fps) | %ux%u scene %ux%u (x%.2f) | msaa %ux aniso %ux",
                  rhi::backendName(m_dev->caps().backend), m_dev->caps().gpuName, static_cast<f64>(m_frameMsSmooth),
                  static_cast<f64>(m_frameMsSmooth > 0.0f ? 1000.0f / m_frameMsSmooth : 0.0f), width, height, m_sceneW, m_sceneH,
                  static_cast<f64>(m_scale), m_renderer.stats().msaa, m_renderer.stats().anisotropy);
    std::snprintf(lines[n++], sizeof(lines[0]), "ve %u/%u (xa %u, mask %u) | draw %u (skin %u, troi %u, prepass %u) | tri %.0fk | cull %.2f ms record %.2f ms | pso %u",
                  s.visible, s.renderables, s.viewCulled, s.maskCulled, s.drawCalls, s.skinnedDraws, s.skyDraws, s.prepassDraws,
                  static_cast<f64>(s.triangles) / 1e3, static_cast<f64>(s.cullMs), static_cast<f64>(s.recordMs), s.pipelines);
    if (m_hasEnv) {
        std::snprintf(lines[n++], sizeof(lines[0]), "env %s | %02d:%02d %s | profile %u->%u t=%.2f dem %.2f | sun (%.2f %.2f %.2f) amb (%.2f %.2f %.2f) haze (%.2f %.2f %.2f) | suong mode %u d=%.4f x%.2f",
                      m_zoneName, static_cast<int>(m_envInput.hour), static_cast<int>((m_envInput.hour - static_cast<f32>(static_cast<int>(m_envInput.hour))) * 60.0f),
                      weatherName(m_envInput.weather), m_envResult.slotA, m_envResult.slotB,
                      static_cast<f64>(m_envResult.t), static_cast<f64>(m_envResult.night), static_cast<f64>(m_light.envSun.x),
                      static_cast<f64>(m_light.envSun.y), static_cast<f64>(m_light.envSun.z), static_cast<f64>(m_light.envAmbient.x),
                      static_cast<f64>(m_light.envAmbient.y), static_cast<f64>(m_light.envAmbient.z), static_cast<f64>(m_light.envHaze.x),
                      static_cast<f64>(m_light.envHaze.y), static_cast<f64>(m_light.envHaze.z), m_light.envFogMode,
                      static_cast<f64>(m_light.envFogRate), static_cast<f64>(m_light.envFogScale));
    }
    if (m_gpuTimed) {
        std::snprintf(lines[n++], sizeof(lines[0]), "GPU %.1f ms: upload+bong %.1f | scene %.1f | vfx+blit %.1f | hud %.1f | ui %.1f",
                      static_cast<f64>(m_gpuTotalMs), static_cast<f64>(m_gpuMs[0]), static_cast<f64>(m_gpuMs[1]),
                      static_cast<f64>(m_gpuMs[2]), static_cast<f64>(m_gpuMs[3]), static_cast<f64>(m_gpuMs[4]));
    }
    {
        const renderer::GovernorStats& g = m_governor.stats();
        std::snprintf(lines[n++], sizeof(lines[0]), "governor %s | scale dong %.2f (%.1f ms / muc tieu %.0f; ha %u, tang %u) | nhiet %s (tran %.2f) | RSS %.0f MB%s | pso san %u",
                      g.enabled ? "bat" : "tat", static_cast<f64>(g.scale), static_cast<f64>(g.msAvg),
                      static_cast<f64>(CVarRegistry::find("r.governorTargetMs")->asFloat()), g.downs, g.ups,
                      platform::thermalStatusName(g.thermal), static_cast<f64>(g.thermalCap), static_cast<f64>(m_rssNow) / 1e6,
                      g.memoryPressure ? " (ap luc)" : "", s.pipelinesWarm);
    }
    std::snprintf(lines[n++], sizeof(lines[0]), "bong %s%s | caster %u, draw %u, %.2f ms | blob %u | bong tinh %s | probe %u scene, %u instance",
                  s.shadowMode == 0 ? "blob" : s.shadowMode == 1 ? "CSM x1" : "CSM x2",
                  s.shadowMode ? (s.shadowRes >= 2048 ? " 2048" : s.shadowRes >= 1024 ? " 1024" : s.shadowRes >= 512 ? " 512" : " <512") : "",
                  s.shadowCasters, s.shadowDraws, s.shadowMs, s.blobs, s.staticShadow ? "co" : "khong", s.probeScenes,
                  s.probedInstances);
    std::snprintf(lines[n++], sizeof(lines[0]), "GPU vb %.1f ib %.1f tex %.1f MB (0 ref %.1f) | cell %u/%u thay, %u chi tiet, hlod %u, PVS loai %u | load %u/%u%s",
                  static_cast<f64>(s.gpuVertexBytes) / 1e6, static_cast<f64>(s.gpuIndexBytes) / 1e6,
                  static_cast<f64>(s.gpuTextureBytes) / 1e6, static_cast<f64>(s.gpuUnusedBytes) / 1e6, s.cellsVisible, s.cells,
                  s.cellsDetail, s.hlodVisible, s.cellsPvsCulled, s.loadDone, s.loadTotal, m_renderer.isSceneReady() ? "" : " (dang nap)");
    std::snprintf(lines[n++], sizeof(lines[0]), "skin %u (anim %u, lod %u, dung %u, an %u, %.2f ms) | npc %u/%u | world %u entity %.2f ms | audio %s %u/%u voice, %u nguon | RSS %.0f MB",
                  s.skins, s.skinsAnimated, s.skinsLod, s.skinsFrozen, s.skinsHidden, static_cast<f64>(s.animMs), m_world.npcs().stats().spawned,
                  m_world.npcs().stats().entries, m_world.stats().entities, static_cast<f64>(m_world.stats().updateMs),
                  m_audio.isInitialized() ? m_audio.stats().backend : "tat", m_audio.stats().voicesActive,
                  m_audio.isInitialized() ? m_audio.stats().voicesStarted : 0u, m_world.stats().audioSources,
                  static_cast<f64>(platform::queryProcessResidentBytes()) / 1e6);
    if (m_script.isInitialized()) {
        const script::ScriptStats& sc = m_script.stats();
        std::snprintf(lines[n++], sizeof(lines[0]), "script %u module, %u hook, %u timer, %.2f ms, %u KB, %u loi, %u reload, %u qua ngan sach%s",
                      sc.modules, sc.hooks, sc.timers, static_cast<f64>(sc.updateMs), sc.memoryKb, sc.errors, sc.reloads,
                      sc.budgetWarnings, sc.budgetBreaks ? " (da ngat)" : "");
    }
    if (m_net.isInitialized()) {
        const net::NetStats& ns = m_net.stats();
        const framework::ReplicationStats& rs = m_mmo.replication().stats();
        std::snprintf(lines[n++], sizeof(lines[0]),
                      "net %s %s:%u | rtt %u ms (kcp %u) | %u entity, snapshot %llu, input %llu, correction %u (%.2f m), ngoai suy %llu | in %.0f KB out %.0f KB, retrans %u%s",
                      framework::mmoStageName(m_mmo.stage()), m_serverHost, m_serverPort, ns.rttMs, ns.kcpRttMs, rs.entities,
                      static_cast<unsigned long long>(rs.snapshots), static_cast<unsigned long long>(m_mmo.stats().inputsSent),
                      rs.corrections, static_cast<f64>(rs.lastCorrectionM), static_cast<unsigned long long>(rs.extrapolations),
                      static_cast<f64>(ns.bytesRecv) / 1024.0, static_cast<f64>(ns.bytesSent) / 1024.0, ns.retransmits,
                      m_mmo.stage() == framework::MmoStage::Failed ? m_mmo.lastError() : "");
        if (m_combat.isInitialized()) {
            const framework::CombatStats& cs = m_combat.stats();
            const u64 nowMs = net::nowMs();
            const framework::ReplicatedEntity* t = cs.target ? m_mmo.replication().find(cs.target) : nullptr;
            char tgt[96] = "khong (Tab)";
            if (t && hasPlayer) {
                const float3 pp = m_world.registry().get<world::LocalTransform>(m_player).position;
                std::snprintf(tgt, sizeof(tgt), "%s #%u hp %d/%d %.0f m", t->name, t->netId, t->hp, t->hpMax,
                              static_cast<f64>(distance(t->pos, pp)));
            }
            std::snprintf(lines[n++], sizeof(lines[0]),
                          "combat: muc tieu %s | cd 1:%.1f 2:%.1f 3:%.1f s | cast %u, trung %u (%lld dmg), chiu %u (%lld), tu choi %u/%u, tre %u ms",
                          tgt, static_cast<f64>(m_combat.cooldownLeftMs(1, nowMs)) / 1000.0,
                          static_cast<f64>(m_combat.cooldownLeftMs(2, nowMs)) / 1000.0,
                          static_cast<f64>(m_combat.cooldownLeftMs(3, nowMs)) / 1000.0, cs.casts, cs.hits,
                          static_cast<long long>(cs.damageDealt), cs.hitsTaken, static_cast<long long>(cs.damageTaken),
                          cs.rejectedLocal, cs.rejectedServer, cs.lastResultMs);
        }
    }
    if (m_ui.isInitialized()) {
        const ui::UiStats& us = m_ui.stats();
        std::snprintf(lines[n++], sizeof(lines[0]), "ui %u man hinh, %u/%u widget ve, %u hang list, %u draw, %u dinh, %u glyph (atlas %u%%), layout %.2f + ve %.2f ms, dp %.2f",
                      us.screens, us.widgetsDrawn, us.widgets, us.listRows, us.draws, us.vertices, us.glyphs, us.atlasUsedPct,
                      static_cast<f64>(us.layoutMs), static_cast<f64>(us.buildMs), static_cast<f64>(m_ui.dpScale()));
    }
    if (m_vfx.isInitialized()) {
        const vfx::VfxStats& vs = m_vfx.stats();
        std::snprintf(lines[n++], sizeof(lines[0]),
                      "vfx %u instance (%u cull), %u node, %u/%u hat ve (%u con), %u quad, %u mesh, %u draw, fill %.2fx man (throttle %.2f, %u node tat), sim %.2f + dung %.2f ms%s",
                      vs.instances, vs.culled, vs.emitters, vs.particlesDrawn, vs.particles, vs.children, vs.quads, vs.meshInstances, vs.draws,
                      static_cast<f64>(vs.fillScreens), static_cast<f64>(vs.throttle), vs.throttledEmitters, static_cast<f64>(vs.simMs),
                      static_cast<f64>(vs.buildMs), vs.halfResActive ? " | half-res" : "");
    }
    if (hasPlayer) {
        const float3 p = m_world.registry().get<world::LocalTransform>(m_player).position;
        const world::Locomotion& lo = m_world.registry().get<world::Locomotion>(m_player);
        const world::CharacterBody& body = m_world.registry().get<world::CharacterBody>(m_player);
        const char* st[3] = {"idle", "walk", "run"};
        std::snprintf(lines[n++], sizeof(lines[0]), "nguoi choi (%.1f, %.1f, %.1f) %.1f m/s %s%s | cham/click xuong dat = di toi",
                      static_cast<f64>(p.x), static_cast<f64>(p.y), static_cast<f64>(p.z), static_cast<f64>(lo.speed),
                      lo.state < 3 ? st[lo.state] : "-", body.grounded ? "" : " (roi)");
    }
    std::snprintf(lines[n++], sizeof(lines[0]), "F1 di bo | F2 clip | F3 debug view: %s | F4 HUD | F5 hinh debug | Space tu xoay%s",
                  debugViewName(dv ? dv->asInt() : 0), m_combat.isInitialized() ? " | Tab muc tieu | 1/2/3 ky nang" : "");
    TE_ASSERT(n <= 16, "HUD qua nhieu dong");
    f32 maxW = 0.0f;
    for (u32 i = 0; i < n; ++i) {
        const f32 w = DebugDraw::textWidth(lines[i], scale);
        maxW = w > maxW ? w : maxW;
    }
    m_debug.rect(x - 4.0f * scale, y - 4.0f * scale, maxW + 8.0f * scale, lh * static_cast<f32>(n) + 8.0f * scale,
                 DebugDraw::rgba(0, 0, 0, 150));
    for (u32 i = 0; i < n; ++i) {
        m_debug.text(x, y, scale, i == 0 ? yellow : (i + 1 == n ? grey : white), lines[i]);
        y += lh;
    }
}

void ViewerApp::logStats() const {
    const renderer::SceneRenderStats& s = m_renderer.stats();
    const DeviceStats& d = m_dev->stats();
    TE_LOG_INFO("actors", "frame=%u ms=%.2f total=%u drawn=%u culled=%u hidden=%u dropped=%u shared=%u "
                "palettes=%u bytes=%u boneLod=%u draws=%u rss=%.1fMB",
                m_frame, static_cast<double>(m_frameMsSmooth), s.actors, s.actorsDrawn, s.actorsCulled,
                s.actorsHidden, s.actorsDropped, s.sharedPoses, s.palettes, s.paletteBytes, s.boneLod, s.skinnedDraws,
                static_cast<double>(platform::queryProcessResidentBytes()) / 1e6);
    char playerText[400] = "";
    if (world::valid(m_player) && m_world.registry().valid(m_player)) {
        const float3 p = m_world.registry().get<world::LocalTransform>(m_player).position;
        const world::Locomotion& lo = m_world.registry().get<world::Locomotion>(m_player);
        const world::CharacterBody& body = m_world.registry().get<world::CharacterBody>(m_player);
        const char* st[3] = {"idle", "walk", "run"};
        std::snprintf(playerText, sizeof(playerText), " | player (%.1f, %.1f, %.1f) %.1f m/s %s%s", static_cast<f64>(p.x),
                      static_cast<f64>(p.y), static_cast<f64>(p.z), static_cast<f64>(lo.speed), lo.state < 3 ? st[lo.state] : "-",
                      body.grounded ? "" : " (roi)");
    }
    if (m_net.isInitialized()) {
        const net::NetStats& ns = m_net.stats();
        const framework::ReplicationStats& rs = m_mmo.replication().stats();
        const usize used = std::strlen(playerText);
        std::snprintf(playerText + used, sizeof(playerText) - used,
                      " | net %s rtt %u ms, %u entity, snap %llu, input %llu, corr %u (%.2f m), extrap %llu, in %.0f out %.0f KB",
                      framework::mmoStageName(m_mmo.stage()), ns.rttMs, rs.entities, static_cast<unsigned long long>(rs.snapshots),
                      static_cast<unsigned long long>(m_mmo.stats().inputsSent), rs.corrections, static_cast<f64>(rs.lastCorrectionM),
                      static_cast<unsigned long long>(rs.extrapolations), static_cast<f64>(ns.bytesRecv) / 1024.0,
                      static_cast<f64>(ns.bytesSent) / 1024.0);
    }
    TE_LOG_INFO("sample",
                "visible %u/%u | draw %u | instance %u | tri %llu | lod %u/%u/%u/%u | cull %.2f ms record %.2f ms | "
                "GPU vb %.1f ib %.1f tex %.1f MB (0 ref %.1f, xoa %u) | pipelines %u | dev buf %.1f tex %.1f MB | "
                "scene %u load %u/%u%s | cell %u/%u thay, %u chi tiet (%u dang nap), hlod ve %u, %u o nhom, %u bi che, PVS loai %u | "
                "skin %u (%u anim, %u lod, %u dung, %u an, %.2f ms) draw skin %u | npc %u/%u (an %u) | world %u entity, %u transform, "
                "%u root dong bo, %.2f ms%s | audio %s %u voice (%u phat, %u lay cho) %u nguon | script %u module %u hook "
                "%u timer %.2f ms %u KB %u loi %u reload | ui %u man hinh %u/%u widget %u hang %u draw %u glyph %.2f ms | vfx %u inst %u hat %u draw fill %.2fx%s | RSS %.0f MB | gpu %.1f ms (bong %.1f scene %.1f vfx+blit %.1f hud %.1f ui %.1f)",
                s.visible, s.renderables, s.drawCalls, s.instances, static_cast<unsigned long long>(s.triangles),
                s.lodHistogram[0], s.lodHistogram[1], s.lodHistogram[2], s.lodHistogram[3], s.cullMs, s.recordMs,
                static_cast<double>(s.gpuVertexBytes) / 1e6, static_cast<double>(s.gpuIndexBytes) / 1e6,
                static_cast<double>(s.gpuTextureBytes) / 1e6, static_cast<double>(s.gpuUnusedBytes) / 1e6, s.evictions,
                s.pipelines, static_cast<double>(d.bufferBytes) / 1e6, static_cast<double>(d.textureBytes) / 1e6,
                s.scenes, s.loadDone, s.loadTotal, m_renderer.isSceneReady() ? "" : " (dang nap)", s.cellsVisible,
                s.cells, s.cellsDetail, s.cellsLoading, s.hlodVisible, s.cellGroups, s.cellsCovered, s.cellsPvsCulled,
                s.skins, s.skinsAnimated, s.skinsLod, s.skinsFrozen, s.skinsHidden, s.animMs, s.skinnedDraws,
                m_world.npcs().stats().spawned, m_world.npcs().stats().entries, m_world.npcs().stats().hiddenQuest,
                m_world.stats().entities, m_world.stats().transformsUpdated, m_world.stats().sceneRootsSynced,
                m_world.stats().updateMs, playerText, m_audio.isInitialized() ? m_audio.stats().backend : "tat",
                m_audio.stats().voicesActive, m_audio.stats().voicesStarted, m_audio.stats().voicesStolen,
                m_world.stats().audioSources, m_script.stats().modules, m_script.stats().hooks, m_script.stats().timers,
                static_cast<double>(m_script.stats().updateMs), m_script.stats().memoryKb, m_script.stats().errors,
                m_script.stats().reloads, m_ui.stats().screens, m_ui.stats().widgetsDrawn, m_ui.stats().widgets, m_ui.stats().listRows,
                m_ui.stats().draws, m_ui.stats().glyphs, static_cast<double>(m_ui.stats().layoutMs + m_ui.stats().buildMs),
                m_vfx.stats().instances, m_vfx.stats().particles, m_vfx.stats().draws, static_cast<double>(m_vfx.stats().fillScreens),
                m_vfx.stats().halfResActive ? " half" : "", static_cast<double>(platform::queryProcessResidentBytes()) / 1e6,
                static_cast<double>(m_gpuTotalMs), static_cast<double>(m_gpuMs[0]), static_cast<double>(m_gpuMs[1]),
                static_cast<double>(m_gpuMs[2]), static_cast<double>(m_gpuMs[3]), static_cast<double>(m_gpuMs[4]));
}

void ViewerApp::setQuests(const char* spec) {
    using namespace world;
    m_questTable.clear();
    m_questSrc = NpcQuestSource{NpcQuestMode::Window};
    if (!spec || std::strcmp(spec, "window") == 0) return;
    if (std::strcmp(spec, "none") == 0) {
        m_questSrc.mode = NpcQuestMode::None;
        return;
    }
    if (std::strcmp(spec, "all") == 0) {
        m_questSrc.mode = NpcQuestMode::All;
        return;
    }
    // id=a|c|s[m],id=...
    const char* p = spec;
    while (*p) {
        char* end = nullptr;
        const unsigned long id = std::strtoul(p, &end, 10);
        if (end == p || *end != '=') {
            TE_LOG_WARN("sample", "--quests: bo qua '%s' (can id=a|c|s[m])", p);
            break;
        }
        QuestEntry q{static_cast<u32>(id), {}};
        for (p = end + 1; *p && *p != ','; ++p) {
            if (*p == 'a') q.info.stage = QuestStage::Accepted;
            else if (*p == 'c') q.info.stage = QuestStage::Complete;
            else if (*p == 's') q.info.stage = QuestStage::Submitted;
            else if (*p == 'm') q.info.main = true;
        }
        m_questTable.pushBack(q);
        if (*p == ',') ++p;
    }
    m_questSrc.mode = NpcQuestMode::Query;
    m_questSrc.query = &ViewerApp::queryQuest;
    m_questSrc.user = this;
}

world::QuestInfo ViewerApp::queryQuest(void* user, u32 id) {
    const auto* self = static_cast<const ViewerApp*>(user);
    for (usize i = 0; i < self->m_questTable.size(); ++i) {
        if (self->m_questTable[i].id == id) return self->m_questTable[i].info;
    }
    return world::QuestInfo{};
}

bool ViewerApp::saveScreenshotPpm(const char* path) {
    Vector<u8> rgba(systemAllocator(), MemTag::Game);
    u32 w = 0, h = 0;
    if (!m_dev->readbackSwapchain(rgba, w, h)) {
        TE_LOG_ERROR("sample", "readbackSwapchain that bai");
        return false;
    }
    char header[64];
    const int hl = std::snprintf(header, sizeof(header), "P6\n%u %u\n255\n", w, h);
    Vector<u8> file(systemAllocator(), MemTag::Game);
    file.resize(static_cast<usize>(hl) + static_cast<usize>(w) * h * 3);
    std::memcpy(file.data(), header, static_cast<usize>(hl));
    u8* dst = file.data() + hl;
    for (usize i = 0; i < static_cast<usize>(w) * h; ++i) {
        dst[i * 3 + 0] = rgba[i * 4 + 0];
        dst[i * 3 + 1] = rgba[i * 4 + 1];
        dst[i * 3 + 2] = rgba[i * 4 + 2];
    }
    const bool ok = platform::writeFile(path, Span<const u8>(file.data(), file.size()));
    TE_LOG_INFO("sample", "screenshot %ux%u -> %s (%s)", w, h, path, ok ? "ok" : "LOI");
    return ok;
}

// --- mang: --server host:port (framework/mmo_client.h + te_devserver) ---

void ViewerApp::initNet() {
    net::NetConfig nc; // thread net 5 ms; KCP/UDP, fallback TCP cung cong
    if (m_serverTcp) nc.transport = net::TransportKind::Tcp;
    if (!m_net.init(nc)) {
        TE_LOG_WARN("sample", "net: khong khoi tao duoc");
        return;
    }
    framework::MmoClientConfig mc;
    mc.host = m_serverHost;
    mc.port = m_serverPort;
    mc.account = m_account;
    mc.replication.interpBufferMs = 150;
    mc.reconnectAttempts = 3;
    m_bridge.app = this;
    if (!m_mmo.init(m_net, mc, &m_bridge, &m_bridge) || !m_mmo.connect()) {
        TE_LOG_WARN("sample", "net: khong ket noi duoc %s:%u", m_serverHost, m_serverPort);
        return;
    }
    framework::SkillTable skills; // bang mac dinh; scripts/combat.luau co the te.combat.define() de thay
    framework::SkillTable::defaults(skills);
    m_combat.init(m_mmo, skills, &m_bridge);
    if (m_script.isInitialized()) m_combat.attachScript(&m_script);
    TE_LOG_INFO("sample", "net: ket noi %s:%u, account '%s'; Tab = doi muc tieu, 1/2/3 = ky nang", m_serverHost, m_serverPort,
                m_account);
}

bool ViewerApp::connectServer(const char* host, u16 port, const char* account, bool tcp) {
    if (!host || !host[0]) return false;
    disconnectServer();
    std::snprintf(m_serverHostBuf, sizeof(m_serverHostBuf), "%s", host);
    std::snprintf(m_accountBuf, sizeof(m_accountBuf), "%s", account && account[0] ? account : "viewer");
    m_serverHost = m_serverHostBuf;
    m_serverPort = port;
    m_serverTcp = tcp;
    m_account = m_accountBuf;
    initNet();
    return m_net.isInitialized() && m_mmo.stage() != framework::MmoStage::Idle;
}

void ViewerApp::disconnectServer() {
    if (!m_net.isInitialized()) return;
    m_combat.shutdown();
    m_mmo.shutdown(); // despawn entity mang qua bridge
    m_net.shutdown();
    m_damageNumbers.clear();
    TE_LOG_INFO("sample", "net: da ngat");
}

void ViewerApp::loadPlacements() {
    m_placementsDone = true;
    if (!m_placements.load(m_placementsPath)) {
        TE_LOG_WARN("sample", "placements: khong doc duoc '%s'", m_placementsPath);
        return;
    }
    u32 ok = 0;
    for (const framework::Placement& p : m_placements.items) {
        world::LocalTransform lt;
        lt.position = p.pos;
        lt.rotation = quat::fromAxisAngle(float3::unitY(), p.yaw);
        lt.scale = float3(p.scale, p.scale, p.scale);
        if (!m_res.hasAsset(p.sceneId()) && m_useManifest) m_res.mountScenePaks(p.sceneId());
        const world::Entity e = m_world.addSceneEntity(p.name[0] ? p.name : p.scene, p.sceneId(), lt);
        m_placed.pushBack(e);
        if (world::valid(e)) ++ok;
    }
    TE_LOG_INFO("sample", "placements '%s' (zone %s): %u/%u object dat them (%u dong bo qua)", m_placementsPath, m_placements.zone, ok,
                static_cast<u32>(m_placements.items.size()), m_placements.skipped);
}

void ViewerApp::sendRemoteStat() {
    char line[320];
    const renderer::SceneRenderStats& rs = m_renderer.stats();
    std::snprintf(line, sizeof(line), "ms=%.1f fps=%.0f draw=%u visible=%u/%u tri=%llu ent=%u rss=%llu net=%s rtt=%u script_err=%u",
                  static_cast<f64>(m_frameMsSmooth), m_frameMsSmooth > 0.0f ? 1000.0 / static_cast<f64>(m_frameMsSmooth) : 0.0, rs.drawCalls,
                  rs.visible, rs.renderables, static_cast<unsigned long long>(rs.triangles), m_world.stats().entities,
                  static_cast<unsigned long long>(m_rssNow >> 20), framework::mmoStageName(m_mmo.stage()), m_mmo.stats().rttMs,
                  m_script.isInitialized() ? m_script.stats().errors : 0u);
    m_remote.sendStat(line);
}

void ViewerApp::updateRemote(f32 dt) {
    const u64 nowMs = net::nowMs();
    m_remote.update(nowMs);
    if (!m_remote.connected()) return;
    m_remoteStatAccum += dt;
    if (m_remoteStatAccum >= 1.0f) {
        m_remoteStatAccum = 0.0f;
        sendRemoteStat();
    }
    framework::RemoteCommand c;
    while (m_remote.poll(c)) {
        ++m_remoteCmds;
        if (std::strcmp(c.cmd, "cvar") == 0) {
            char name[64] = {}, value[64] = {};
            if (std::sscanf(c.args, "%63s %63s", name, value) == 2 && CVarRegistry::set(name, value)) {
                TE_LOG_INFO("sample", "remote: cvar %s = %s", name, value);
                m_remote.sendOk("cvar");
            } else {
                m_remote.sendErr("cvar", c.args);
            }
        } else if (std::strcmp(c.cmd, "goto") == 0) {
            float x = 0, y = 0, z = 0;
            if (std::sscanf(c.args, "%f %f %f", &x, &y, &z) == 3 && gotoPosition(float3(x, y, z))) m_remote.sendOk("goto");
            else m_remote.sendErr("goto", "khong co duong / khong co nguoi choi");
        } else if (std::strcmp(c.cmd, "script") == 0) {
            if (m_script.isInitialized() && !c.payload.empty()) {
                char name[96];
                std::snprintf(name, sizeof(name), "remote:%s", c.args[0] ? c.args : "script");
                const bool ok = m_script.runSource(name, reinterpret_cast<const char*>(c.payload.data()), c.payload.size()).isValid();
                TE_LOG_INFO("sample", "remote: script '%s' (%u byte): %s", c.args, static_cast<u32>(c.payload.size()), ok ? "ok" : m_script.lastError());
                if (ok) m_remote.sendOk("script");
                else m_remote.sendErr("script", m_script.lastError());
            } else {
                m_remote.sendErr("script", "khong co script system / rong");
            }
        } else if (std::strcmp(c.cmd, "reload") == 0) {
            u32 n = 0;
            for (u32 i = 0; i < m_res.pakCount(); ++i) n += m_res.reloadPak(i) ? 1u : 0u;
            TE_LOG_INFO("sample", "remote: reload %u/%u pak", n, m_res.pakCount());
            m_remote.sendOk("reload");
        } else if (std::strcmp(c.cmd, "hud") == 0) {
            m_hud = !m_hud;
            m_remote.sendOk("hud");
        } else if (std::strcmp(c.cmd, "stat") == 0) {
            sendRemoteStat();
        } else if (std::strcmp(c.cmd, "ping") == 0) {
            m_remote.sendOk("ping");
        } else {
            m_remote.sendErr(c.cmd, "lenh la");
        }
    }
}

void ViewerApp::updateNet(f32 dt) {
    m_net.update(dt);
    m_mmo.update(dt);
    if (m_combat.isInitialized()) m_combat.update(net::nowMs());
    if (!m_mmo.inZone()) return;
    const bool hasPlayer = world::valid(m_player) && m_world.registry().valid(m_player);
    if (!hasPlayer) return;
    // Gui input 20 Hz (tick server): vi tri du doan = vi tri nhan vat sau world.update (click-to-move chay cuc bo)
    m_netSendAccum += dt;
    const f32 period = 1.0f / static_cast<f32>(m_mmo.config().replication.tickHz);
    while (m_netSendAccum >= period) {
        m_netSendAccum -= period;
        const world::LocalTransform& lt = m_world.registry().get<world::LocalTransform>(m_player);
        const world::Locomotion& lo = m_world.registry().get<world::Locomotion>(m_player);
        const u8 flags = lo.speed >= lo.runSpeed ? static_cast<u8>(proto::MoveFlags::Running) : 0;
        m_mmo.sendMoveInput(lt.position, world::yawOf(lt.rotation), flags);
    }
}

void ViewerApp::NetBridge::onZoneReady(const proto::S2C_ZoneReady& z) {
    if (!world::valid(app->m_player) || !app->m_world.registry().valid(app->m_player)) return;
    float3 p(z.spawnPos.x, z.spawnPos.y, z.spawnPos.z);
    float3 hit;
    // tia ngan tu 2 m tren vi tri server (tranh trung mai/tan cay khi ban tu cao); khong trung -> tia dai tu 100 m;
    // van khong -> spawn server ngoai dia hinh: giu vi tri hien tai
    if (app->m_world.pickGround(p + float3(0.0f, 2.0f, 0.0f), float3(0.0f, -1.0f, 0.0f), 8.0f, hit, p.y)) {
        p = hit;
    } else if (app->m_world.pickGround(p + float3(0.0f, 100.0f, 0.0f), float3(0.0f, -1.0f, 0.0f), 400.0f, hit, p.y)) {
        p = hit;
    } else if (app->m_world.collision().valid()) {
        TE_LOG_WARN("sample", "net: spawn server (%.1f %.1f %.1f) khong co nen -> giu vi tri hien tai", static_cast<f64>(p.x),
                    static_cast<f64>(p.y), static_cast<f64>(p.z));
        p = app->m_world.registry().get<world::LocalTransform>(app->m_player).position;
    }
    world::setLocalPosition(app->m_world.registry(), app->m_player, p);
    world::setLocalRotation(app->m_world.registry(), app->m_player, quat::fromAxisAngle(float3::unitY(), z.spawnYaw));
    app->m_world.registry().get<world::NavAgent>(app->m_player).count = 0; // bo duong di cu
    app->m_rig.target = p + float3(0.0f, 1.5f, 0.0f);
    if (app->m_hasGoto) app->m_world.moveTo(app->m_player, app->m_goto); // --goto ap lai tu vi tri spawn server
    TE_LOG_INFO("sample", "net: vao zone %u, net id %u, spawn (%.1f %.1f %.1f)", z.zoneId, z.ownNetId, static_cast<f64>(p.x),
                static_cast<f64>(p.y), static_cast<f64>(p.z));
}

void ViewerApp::NetBridge::onSpawn(framework::ReplicatedEntity& e, const proto::EntitySpawn& spawn) {
    if (e.own) {
        e.entity = entt::to_integral(app->m_player);
        return;
    }
    // template 0 = nguoi choi khac -> prefab nguoi choi; Boss -> boss_dongkulong; khac -> NPC mau (npc_10yingwei) neu co trong pak
    const char* prefab = e.templateId == 0 ? app->m_playerPrefab
                         : e.kind == static_cast<u8>(proto::EntityKind::Boss) ? "boss_dongkulong"
                                                                               : "npc_10yingwei";
    char path[256];
    std::snprintf(path, sizeof(path), "scenes/%s", prefab);
    resource::AssetId sid = resource::makeAssetId(path);
    if (!app->m_res.hasAsset(sid) && app->m_useManifest) app->m_res.mountScenePaks(sid);
    if (!app->m_res.hasAsset(sid)) {
        prefab = app->m_playerPrefab;
        std::snprintf(path, sizeof(path), "scenes/%s", prefab);
        sid = resource::makeAssetId(path);
        if (!app->m_res.hasAsset(sid)) return;
    }
    world::LocalTransform t;
    t.position = float3(spawn.pos.x, spawn.pos.y, spawn.pos.z);
    t.rotation = quat::fromAxisAngle(float3::unitY(), spawn.yaw);
    const world::Entity ent = app->m_world.addSceneEntity(e.name, sid, t);
    if (!world::valid(ent)) return;
    world::Locomotion lo; // khong NavAgent/CharacterBody: vi tri do replication dat, chi doi clip theo speed
    const char* clipNames[3] = {"idle", "walk", "run"};
    resource::AssetId* clips[3] = {&lo.idle, &lo.walk, &lo.run};
    for (int i = 0; i < 3; ++i) {
        std::snprintf(path, sizeof(path), "animations/%s/%s", prefab, clipNames[i]);
        const resource::AssetId id = resource::makeAssetId(path);
        if (app->m_res.hasAsset(id)) *clips[i] = id;
    }
    app->m_world.registry().emplace<world::Locomotion>(ent, lo);
    e.entity = entt::to_integral(ent);
}

void ViewerApp::NetBridge::onDespawn(framework::ReplicatedEntity& e) {
    if (e.own || e.entity == ~0u) return;
    const world::Entity ent = static_cast<world::Entity>(e.entity);
    if (app->m_world.registry().valid(ent)) app->m_world.destroyEntity(ent);
    e.entity = ~0u;
}

void ViewerApp::NetBridge::onState(framework::ReplicatedEntity& e) {
    if (e.own) {
        if (e.hpMax > 0 && app->m_actorReady) {
            if (e.hp <= 0) app->playAction("death", true);
            else if (app->m_controller.state() == animation::State::Death) app->playAction("reset", true);
        }
        return;
    }
    if (e.entity == ~0u) return;
    const world::Entity ent = static_cast<world::Entity>(e.entity);
    world::Registry& reg = app->m_world.registry();
    if (!reg.valid(ent)) return;
    float3 p = e.pos;
    float3 hit; // server dev khong co dia hinh -> bam nen cuc bo
    if (app->m_world.pickGround(p + float3(0.0f, 2.0f, 0.0f), float3(0.0f, -1.0f, 0.0f), 8.0f, hit, p.y)) {
        p.y = hit.y;
        ++app->m_netSnapsY;
    }
    world::LocalTransform t = reg.get<world::LocalTransform>(ent);
    t.position = p;
    t.rotation = quat::fromAxisAngle(float3::unitY(), e.yaw);
    world::setLocal(reg, ent, t);
    if (world::Locomotion* lo = reg.try_get<world::Locomotion>(ent)) lo->speed = e.speed;
}

void ViewerApp::NetBridge::onOwnCorrection(framework::ReplicatedEntity&, float3 delta, bool snap) {
    if (!world::valid(app->m_player) || !app->m_world.registry().valid(app->m_player)) return;
    const float3 p = app->m_world.registry().get<world::LocalTransform>(app->m_player).position + delta;
    world::setLocalPosition(app->m_world.registry(), app->m_player, p);
    if (snap) app->m_world.registry().get<world::NavAgent>(app->m_player).count = 0;
    TE_LOG_DEBUG("sample", "net: correction %.2f m%s", static_cast<f64>(length(delta)), snap ? " (snap)" : "");
}

void ViewerApp::NetBridge::onChat(const proto::S2C_Chat& c) {
    TE_LOG_INFO("sample", "chat [%u] %s: %s", c.channel, c.from.c_str(), c.text.c_str());
    if (app->m_script.isInitialized()) {
        const script::ScriptArg args[3] = {script::ScriptArg::string(c.from.c_str()), script::ScriptArg::string(c.text.c_str()),
                                           script::ScriptArg::num(c.channel)};
        app->m_script.emitArgs("net:chat", Span<const script::ScriptArg>(args, 3));
    }
}

void ViewerApp::NetBridge::onStage(framework::MmoStage, framework::MmoStage to) {
    if (app->m_script.isInitialized()) {
        const script::ScriptArg args[1] = {script::ScriptArg::string(framework::mmoStageName(to))};
        app->m_script.emitArgs("net:stage", Span<const script::ScriptArg>(args, 1));
    }
}

void ViewerApp::NetBridge::onSkillResult(const proto::S2C_SkillResult& r) {
    if (app->m_combat.isInitialized()) app->m_combat.onSkillResult(r, net::nowMs());
}

void ViewerApp::NetBridge::onCastStart(const framework::SkillDef& skill, u32 targetNetId, float3) {
    app->playAction(skill.id == 1 ? "attack" : "skill", true);
    TE_LOG_INFO("sample", "combat: cast '%s' (%u) -> #%u", skill.name, skill.id, targetNetId);
}

void ViewerApp::NetBridge::onCastRejected(u32 skillId, framework::CastReject why) {
    TE_LOG_INFO("sample", "combat: ky nang %u bi tu choi: %s", skillId, framework::castRejectName(why));
}

void ViewerApp::NetBridge::onHit(u32 casterNetId, u32 targetNetId, i32 damage, u32 skillId) {
    const u32 own = app->m_mmo.ownNetId();
    float3 p{0, 0, 0};
    bool have = false;
    if (targetNetId == own && world::valid(app->m_player) && app->m_world.registry().valid(app->m_player)) {
        app->playAction("hit", true);
        p = app->m_world.registry().get<world::LocalTransform>(app->m_player).position;
        have = true;
    } else if (const framework::ReplicatedEntity* e = app->m_mmo.replication().find(targetNetId)) {
        p = e->pos;
        have = true;
    }
    if (have) {
        DamageNumber d;
        d.pos = p + float3(0.0f, 2.0f, 0.0f);
        d.value = damage;
        d.mine = casterNetId == own;
        app->m_damageNumbers.pushBack(d);
    }
    TE_LOG_DEBUG("sample", "combat: #%u danh #%u -%d (ky nang %u)", casterNetId, targetNetId, damage, skillId);
}

bool ViewerApp::projectToScreen(float3 p, u32 width, u32 height, f32& sx, f32& sy) const {
    const float4 clip = m_lastCam.proj * (m_lastCam.view * float4(p.x, p.y, p.z, 1.0f));
    if (clip.w <= 0.0001f) return false;
    const f32 nx = clip.x / clip.w, ny = clip.y / clip.w;
    if (nx < -1.2f || nx > 1.2f || ny < -1.2f || ny > 1.2f) return false;
    sx = (nx * 0.5f + 0.5f) * static_cast<f32>(width);
    sy = (1.0f - (ny * 0.5f + 0.5f)) * static_cast<f32>(height);
    return true;
}

void ViewerApp::drawCombat(u32 width, u32 height, f32 dt) {
    using renderer::DebugDraw;
    const f32 scale = height >= 1000 ? 2.0f : 1.0f;
    // vong muc tieu + ten/hp tren dau
    if (const framework::ReplicatedEntity* t = m_combat.target() ? m_mmo.replication().find(m_combat.target()) : nullptr) {
        m_debug.circle(t->pos + float3(0.0f, 0.05f, 0.0f), 0.7f, DebugDraw::rgba(255, 70, 50));
        f32 sx, sy;
        if (projectToScreen(t->pos + float3(0.0f, 2.1f, 0.0f), width, height, sx, sy)) {
            char buf[80];
            std::snprintf(buf, sizeof(buf), "%s %d/%d", t->name, t->hp, t->hpMax);
            const f32 w = DebugDraw::textWidth(buf, scale);
            m_debug.text(sx - w * 0.5f, sy, scale, DebugDraw::rgba(255, 120, 90), buf);
        }
    }
    // so damage bay len 1,2 s
    for (usize i = 0; i < m_damageNumbers.size();) {
        DamageNumber& d = m_damageNumbers[i];
        d.t += dt;
        d.pos.y += dt * 1.0f;
        if (d.t > 1.2f) {
            m_damageNumbers.eraseSwap(i);
            continue;
        }
        f32 sx, sy;
        if (projectToScreen(d.pos, width, height, sx, sy)) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "-%d", d.value);
            const u8 alpha = static_cast<u8>(255.0f * (1.0f - d.t / 1.2f));
            const f32 ts = scale * (d.t < 0.15f ? 2.5f : 2.0f);
            m_debug.text(sx - DebugDraw::textWidth(buf, ts) * 0.5f, sy, ts,
                         d.mine ? DebugDraw::rgba(255, 230, 80, alpha) : DebugDraw::rgba(255, 60, 60, alpha), buf);
        }
        ++i;
    }
}
