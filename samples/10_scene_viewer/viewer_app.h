#pragma once
// Sample 10: xem scene da cook (pak) bang SceneRenderer qua world/: scene + NPC la entity (WorldSystem), camera la
// entity co CameraComponent dieu khien boi OrbitRig, phim/chuot/cham gop qua InputMap (cung binding desktop + Android).
#include <te/audio/audio.h>
#include <te/core/core.h>
#include <te/framework/combat.h>
#include <te/framework/mmo_client.h>
#include <te/framework/placements.h>
#include <te/framework/remote.h>
#include <te/net/net.h>
#include <te/platform/input.h>
#include <te/platform/touch.h>
#include <te/renderer/debug_draw.h>
#include <te/renderer/quality.h>
#include <te/renderer/scene_renderer.h>
#include <te/renderer/upscale.h>
#include <te/renderer/zone_env.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>
#include <te/script/script.h>
#include <te/ui/ui.h>
#include <te/vfx/vfx.h>
#include <te/world/input_map.h>
#include <te/world/character_assembler.h>
#include <te/world/world.h>

// Input tho cua frame: host dua nguon co (desktop: keys; Android: touch), ViewerApp map sang hanh dong.
struct ViewerFrameInput {
    const te::platform::InputState* keys = nullptr;
    const te::platform::TouchGestureFrame* touch = nullptr;
    te::Span<const te::platform::TouchEvent> touchEvents; // Android: su kien cham tho cho UI (ngon dau = con tro)
    bool startWalk = false; // --walk: vao che do di bo ngay frame dau
};

class ViewerApp {
public:
    // Goi truoc init: true = nap dong bo (loadScene, do thoi gian); false (mac dinh) = async, renderable hien dan.
    void setSyncLoad(bool sync) { m_syncLoad = sync; }
    // Ngan sach cache GPU (MB, 0 = khong gioi han) va zone streaming: frame 60 them scene2, frame 120 go scene dau.
    void setGpuBudgetMb(te::u32 mb) { m_budgetMb = mb; }
    void setStreamScene(const char* scene2) { m_scene2 = scene2; }
    void setCrashTest(bool on) { m_crashTest = on; } // frame 30: ghi vao null -> thu crash report

    // Soak test: camera tu di vong tron quanh tam zone (ban kinh 0.3 x canh zone, ~6 m/s) de cell nap/tha lien tuc;
    // co --scene2 thi them/go zone 2 moi 600 frame; log RSS/GPU/bo nho moi 600 frame (xem soakReport()).
    void setSoak(bool on) { m_soak = on; }
    // HLOD: scale khoang cach chuyen proxy (0 = tat HLOD, luon chi tiet).
    void setHlodScale(te::f32 scale) { m_hlodScale = scale; }
    // Cach mo pak: Auto (mmap, fallback stream) / Mapped / Stream / Memory (de so RSS).
    void setPakMode(te::resource::PakOpenMode m) { m_pakMode = m; }
    // Uu tien nap theo khoang cach camera (false = FIFO) va ban kinh "gan" de do (m).
    void setLoadPriority(bool on, te::f32 nearDistance) {
        m_loadPriority = on;
        m_nearDistance = nearDistance;
    }
    // Hot-reload: theo doi file pak/manifest, cook lai trong luc chay -> asset doi tu nap lai (desktop dev).
    void setHotReload(bool on) { m_hotReload = on; }
    // Animation cho renderable skinned: clip = ten clip trong "animations/<scene>/<clip>", nullptr = clip dau tien tim
    // thay trong pak, "none" = bind pose. speed nhan dt.
    void setAnimation(const char* clip, te::f32 speed) {
        m_animName = clip;
        m_animSpeed = speed;
    }
    // Khoang cach orbit ban dau = ban kinh canh x scale (0 = tu chon: zone 0.55, nhan vat 2.2).
    void setDistanceScale(te::f32 scale) { m_distScale = scale; }
    // Moi truong zone (asset env/<zone>, lacmap): gio trong ngay (0..24) va thoi tiet; hourSpeed = gio/giay thuc.
    void setEnvironment(te::f32 hour, te::renderer::ZoneWeather weather, te::f32 hourSpeed) {
        m_envInput.hour = hour;
        m_envInput.weather = weather;
        m_hourSpeed = hourSpeed;
    }
    void setEvent(te::u32 a, te::u32 b, te::f32 t) {
        m_envInput.eventA = a;
        m_envInput.eventB = b;
        m_envInput.eventBlend = t;
    }
    // NPC: bang spawn "spawns/<scene>" (neu co trong pak) -> them scene NPC tai vi tri that, phat idle. false = bo qua.
    void setNpc(bool on) { m_npc = on; }
    // Trang thai nhiem vu gia lap cho dieu kien hien NPC: "window" (mac dinh: da qua quest mo, chua toi quest dong),
    // "none" (chua nhan gi), "all" (bo dieu kien), hoac "id=a|c|s[m],..." (a dang lam, c xong chua nop, s da nop; m = chinh).
    void setQuests(const char* spec);
    // Tam orbit ban dau (mac dinh tam canh); khoang cach van = ban kinh canh x dist-scale.
    void setTarget(te::float3 t) {
        m_targetOverride = t;
        m_hasTargetOverride = true;
    }
    // Vi tri mat camera ban dau (yaw/pitch/khoang cach orbit suy tu eye -> target) va FOV doc (do); de so voi demo.
    void setEye(te::float3 e) {
        m_eyeOverride = e;
        m_hasEyeOverride = true;
    }
    void setFovDeg(te::f32 deg) { m_fovDeg = deg; }
    // Nguoi choi: prefab "scenes/<prefab>" (mac dinh npc_duanyu1year) dat tai tam orbit, bam nen; camera theo sau;
    // click/cham xuong dat = di toi do (navmesh/<scene>). nullptr = tat. Can collision/navmesh cua zone trong pak.
    void setCharacter(const char* name) { m_actorName = name; }
    bool equipItem(const char* name);
    bool clearSlot(const char* slot);
    bool playAction(const char* name, bool interrupt);
    const char* actorState() const;
    bool setPlaybackRate(te::f32 rate);
    void setPlayer(const char* prefab) { m_playerPrefab = prefab; }
    // Tu dong ra lenh di toi (x,y,z) o frame 10 (kiem tra click-to-move khong can chuot).
    // Am thanh: bank "audio/<zone>" (BGM + moi truong + nguon dat) qua te::audio; false = khong mo thiet bi.
    void setAudio(bool on) { m_audioOn = on; }
    // App vao nen (Android pause): tam dung am thanh.
    void setPaused(bool paused) { m_audio.setPaused(paused); }
    // Script Luau: file nguon (desktop, hot-reload theo mtime) ngoai module "scripts/viewer" trong pak (neu co).
    void setScript(const char* sourcePath) { m_scriptPath = sourcePath; }
    // --server host:port: ket noi te_devserver (framework/mmo_client.h): nguoi choi gui MoveInput 20 Hz, entity khac noi suy
    void setServer(const char* host, te::u16 port, const char* account, bool tcp = false) {
        m_serverHost = host;
        m_serverPort = port;
        m_serverTcp = tcp;
        if (account && account[0]) m_account = account;
    }
    // UI (te::ui): man hinh "ui/viewer" + font "fonts/default" trong pak (cook --ui/--font); false = tat.
    void setUi(bool on) { m_uiOn = on; }
    void setUiScreen(const char* name) { m_uiScreenName = name; } // man hinh mo luc zone san sang (mac dinh "ui/viewer")
    bool uiWantsText() const { return m_ui.isInitialized() && m_ui.focused(); } // host: Window::setTextInput / ban phim ao
    const char* uiFocusedText() const { return m_ui.isInitialized() ? m_ui.focusedText() : ""; }
    void uiSetFocusedText(const char* text) { if (m_ui.isInitialized()) m_ui.setFocusedText(text); } // IME Android
    void uiKey(te::ui::UiKey k) { if (m_ui.isInitialized()) m_ui.key(k); }
    // Module script trong pak nap khi zone san sang (mac dinh "scripts/viewer" + "scripts/combat"; 20_town thay bang scripts/town).
    void setScriptModules(const char* const* names, te::u32 count) {
        m_scriptModules = names;
        m_scriptModuleCount = count;
    }
    // VFX (te::vfx): hieu ung "vfx/<ten>" trong pak (cook --vfx); half 0 tat / 1 bat / 2 tu dong; budget = so lan man hinh fill.
    void setVfx(bool on, te::u8 half, te::f32 budgetScreens) {
        m_vfxOn = on;
        m_vfxHalf = half;
        m_vfxBudget = budgetScreens;
    }
    // HUD overlay (F4) va hinh debug 3D (F5) luc khoi dong.
    void setHud(bool hud, bool shapes) {
        m_hud = hud;
        m_debugShapes = shapes;
    }
    void setGoto(te::float3 p) {
        m_goto = p;
        m_hasGoto = true;
    }
    // Editor/remote (roadmap 64)
    void setPlacements(const char* path) { m_placementsPath = path; } // bang dat object (framework/placements.h) nap khi zone san sang
    void setRemote(const char* host, te::u16 port, const char* name) { // RemoteClient toi editor (cvar/goto/script/reload)
        m_remoteHost = host;
        m_remotePort = port;
        m_remoteName = name;
    }
    // Noi/ngat server luc dang chay (play-in-editor). connectServer sao chep chuoi.
    bool connectServer(const char* host, te::u16 port, const char* account, bool tcp);
    void disconnectServer();
    bool pickGroundScreen(te::f32 px, te::f32 py, te::u32 width, te::u32 height, te::float3& hit) const; // tia tu man hinh
    void focusCamera(te::float3 target);
    bool gotoPosition(te::float3 p);
    bool runScriptFile(const char* path); // bien dich + chay file Luau (hot-reload theo mtime)
    // Hook click trai trong viewport (truoc click-to-move): tra true = da dung (editor dat object)
    using ClickHook = bool (*)(void* user, te::f32 px, te::f32 py);
    void setClickHook(ClickHook hook, void* user) {
        m_clickHook = hook;
        m_clickUser = user;
    }
    te::world::WorldSystem& world() { return m_world; }
    te::renderer::SceneRenderer& renderer() { return m_renderer; }
    te::resource::ResourceSystem& resources() { return m_res; }
    te::script::ScriptSystem& script() { return m_script; }
    te::framework::MmoClient& mmo() { return m_mmo; }
    te::framework::CombatClient& combat() { return m_combat; }
    bool hasServer() const { return m_serverHost != nullptr; }
    // Doi zone luc dang chay (roadmap 74: thanh <-> pho ban): WorldSystem::switchZone (zone cu giu den khi zone moi san
    // sang), nguoi choi dat tai spawn (neu co) va bam nen; co server -> MmoClient::enterZone(netZoneId) (server dat lai
    // vi tri qua S2C_ZoneReady). Script: te.zone.switch(ten, netZoneId [, x, y, z]) / te.zone.name() / te.zone.switching();
    // su kien "zone:changed"(ten) khi zone moi san sang. false = dang doi zone / ten rong.
    bool requestZone(const char* scene, te::u32 netZoneId, te::float3 spawn, bool hasSpawn);
    const char* zoneName() const { return m_zoneName; }
    bool zoneSwitching() const { return m_pendingZoneName[0] != '\0' || m_zoneSwitchActive; }
    te::world::Entity cameraEntity() const { return m_camera; }
    te::world::Entity playerEntity() const { return m_player; }
    te::f32 frameMs() const { return m_frameMsSmooth; }
    bool sceneReady() const { return m_readyLogged; }
    te::u32 lastWidth() const { return m_lastW; }
    te::u32 lastHeight() const { return m_lastH; }
    const te::renderer::SceneRenderTarget& screenTarget() const { return m_lastScreen; } // swapchain + pre-rotation cua frame vua ve

    bool init(te::rhi::Device* dev, te::Span<const char* const> pakPaths, const char* sceneName);
    // Manifest bo pak theo zone: chi mount pak ma zone can; --scene2 mount them pak zone 2 va go pak zone 1.
    bool initWithManifest(te::rhi::Device* dev, const char* manifestPath, const char* sceneName);
    // Android: manifest doc tu APK, pak mo qua opener (fd + offset trong APK).
    bool initWithManifestMemory(te::rhi::Device* dev, te::Span<const te::u8> manifestBytes,
                                te::resource::ResourceSystem::PakOpener opener, void* user, const char* sceneName);
    // Android: pak doc tu APK assets (PakFile copy bytes, buffer co the huy sau khi goi).
    bool initFromMemory(te::rhi::Device* dev, te::Span<const te::u8> pakBytes, const char* sceneName);
    // Android: pak nam trong APK (fd + offset tu AAsset_openFileDescriptor64) -> mmap thang, khong copy.
    bool initFromFile(te::rhi::Device* dev, te::platform::FileHandle file, te::u64 offset, te::u64 size,
                      const char* sceneName);
    void shutdown();
    // Host da goi beginFrame() truoc va endFrame() sau.
    void render(te::u32 width, te::u32 height, te::f32 dt, te::f32 timeSec, const ViewerFrameInput& in);
    bool saveScreenshotPpm(const char* path);
    const te::renderer::SceneRenderStats& stats() const { return m_renderer.stats(); }
    void logStats() const;

private:
    enum Action : te::u16 {
        OrbitX, OrbitY, Zoom, PanForward, PanRight, ToggleAutoRotate, ToggleWalk, NextAnim, Click,
        CycleDebugView, ToggleHud, ToggleShapes, CycleTarget, Skill1, Skill2, Skill3, NextClothes, NextHair, NextWeapon, NextAction
    };
    void drawHud(te::u32 width, te::u32 height, te::f32 dt);
    bool clickToMove(te::f32 px, te::f32 py, te::u32 width, te::u32 height);
    void bindInput();
    // depth (+ color MSAA theo r.msaa) kich thuoc swapchain, hoac scene_color + depth theo r.renderScale (kich thuoc logic x scale)
    void ensureTargets(te::u32 swW, te::u32 swH, te::u32 logicalW, te::u32 logicalH);
    void soakSample();
    void soakReport() const;
    void playClip(te::u32 index);
    bool initResources();
    bool initScene(const char* sceneName);
    bool mountZoneAndInit(const char* sceneName);

    te::rhi::Device* m_dev = nullptr;
    te::JobSystem m_jobs; // worker giai nen pak + ASTC cho loader async
    te::resource::ResourceSystem m_res;
    te::renderer::SceneRenderer m_renderer;
    te::renderer::DebugDraw m_debug; // overlay: HUD stats + capsule/duong di nguoi choi
    te::audio::AudioSystem m_audio;
    te::script::ScriptSystem m_script;
    const char* m_scriptPath = nullptr;
    te::ui::UiSystem m_ui;
    te::ui::ScreenHandle m_uiScreen;
    bool m_uiOn = true;
    const char* m_uiScreenName = "ui/viewer";
    const char* const* m_scriptModules = nullptr; // null = mac dinh
    te::u32 m_scriptModuleCount = 0;
    te::i32 m_uiPointerId = -1; // ngon cham dang lam con tro UI (Android)
    te::vfx::VfxSystem m_vfx;
    struct VfxClip {
        te::resource::AssetId id;
        te::audio::ClipHandle clip;
    };
    te::Vector<VfxClip> m_vfxClips; // cache clip am thanh cua node VFX (AssetId -> ClipHandle)
    static void vfxSoundThunk(const te::vfx::VfxSoundEvent& e, void* user);
    void vfxSound(const te::vfx::VfxSoundEvent& e);
    bool m_vfxOn = true;
    te::u8 m_vfxHalf = 0;
    te::f32 m_vfxBudget = 2.0f;
    bool m_depthSampled = false;
    bool m_audioOn = true;
    bool m_hud = true, m_debugShapes = true;
    te::f32 m_frameMsSmooth = 0.0f;
    // GPU ms theo pass (timestamp RHI, tre framesInFlight frame, lam muot): 0 upload+bong, 1 scene, 2 vfx+blit, 3 HUD, 4 UI
    te::f32 m_gpuMs[5] = {};
    te::f32 m_gpuTotalMs = 0.0f;
    bool m_gpuTimed = false;
    void markGpu(te::u32 index); // command list rong chi ghi timestamp (ranh gioi pass cua subsystem khac)
    void sampleGpuTimes();
    bool m_syncLoad = false;
    bool m_readyLogged = false;
    bool m_nearLogged = false;
    bool m_loadPriority = true;
    bool m_hotReload = false;
    te::u32 m_hotLogged = 0;
    te::f32 m_nearDistance = 40.0f;
    te::u32 m_framesSinceRequest = 0;
    te::Stopwatch m_loadSw;
    te::u32 m_budgetMb = 0;
    te::f32 m_hlodScale = 1.0f;
    te::resource::PakOpenMode m_pakMode = te::resource::PakOpenMode::Auto;
    te::u64 m_rssBefore = 0;
    const char* m_scene2 = nullptr;
    bool m_soak = false;
    te::f32 m_soakAngle = 0.0f;
    te::u32 m_soakSamples = 0;
    te::u64 m_soakRssFirst = 0, m_soakRssMax = 0, m_soakMemFirst = 0, m_soakGpuMax = 0;
    bool m_useManifest = false;
    const char* m_animName = nullptr;
    te::f32 m_animSpeed = 1.0f;
    te::f32 m_distScale = 0.0f;
    bool m_npc = true;
    bool m_hasTargetOverride = false;
    te::float3 m_targetOverride;
    bool m_hasEyeOverride = false;
    te::float3 m_eyeOverride;
    te::f32 m_fovDeg = 55.0f;
    te::world::WorldSystem m_world; // registry: entity scene, nhom NPC, camera
    te::world::InputMap m_input;
    te::world::OrbitRig m_rig;
    te::world::ZoneHandle m_zone1, m_zone2; // zone chinh / zone phu (soak) hoac zone moi (chuyen canh --scene2)
    bool m_switchLogged = false;
    bool m_crashTest = false;
    te::world::Entity m_camera = te::world::kNullEntity;
    te::world::Entity m_player = te::world::kNullEntity;
    void loadCharacter();
    void updateCharacter(te::f32 dt);
    void cyclePart(te::world::PartSlot slot);
    static void onCue(void*, te::animation::State, const te::animation::Marker&);
    const char* m_actorName = nullptr;
    char m_driverName[192]{};
    te::resource::AssetId m_definition = 0;
    te::u64 m_actorSerial = 0;
    te::resource::character::Definition m_actor;
    te::world::CharacterAssembler m_equipment;
    te::animation::Controller m_controller;
    te::u32 m_actionIndex = 0;
    bool m_actorReady = false;
    const char* m_playerPrefab = "npc_duanyu1year";
    // --- mang (--server) ---
    struct NetBridge final : te::framework::IReplicationListener, te::framework::IMmoClientListener,
                             te::framework::ICombatListener {
        ViewerApp* app = nullptr;
        void onSpawn(te::framework::ReplicatedEntity& e, const te::proto::EntitySpawn& spawn) override;
        void onDespawn(te::framework::ReplicatedEntity& e) override;
        void onState(te::framework::ReplicatedEntity& e) override;
        void onOwnCorrection(te::framework::ReplicatedEntity& own, te::float3 delta, bool snap) override;
        void onStage(te::framework::MmoStage from, te::framework::MmoStage to) override;
        void onZoneReady(const te::proto::S2C_ZoneReady& z) override;
        void onChat(const te::proto::S2C_Chat& c) override;
        void onSkillResult(const te::proto::S2C_SkillResult& r) override;
        // combat
        void onCastStart(const te::framework::SkillDef& skill, te::u32 targetNetId, te::float3 aim) override;
        void onCastRejected(te::u32 skillId, te::framework::CastReject why) override;
        void onHit(te::u32 casterNetId, te::u32 targetNetId, te::i32 damage, te::u32 skillId) override;
    };
    struct DamageNumber {
        te::float3 pos;
        te::i32 value = 0;
        te::f32 t = 0.0f;
        bool mine = true; // minh gay ra (vang) / minh chiu (do)
    };
    void initNet();
    void updateNet(te::f32 dt);
    void drawCombat(te::u32 width, te::u32 height, te::f32 dt); // vong muc tieu + so damage (goi tu drawHud)
    bool projectToScreen(te::float3 p, te::u32 width, te::u32 height, te::f32& sx, te::f32& sy) const;
    te::framework::CombatClient m_combat;
    te::framework::LuauNetContext m_luauNet;
    static void registerLuauExtra(struct lua_State* L, void* user); // te.net/te.combat (framework) + te.zone (viewer)
    char m_zoneName[64] = {};
    char m_pendingZoneName[64] = {};
    te::u32 m_pendingZoneId = 0;
    te::float3 m_pendingZoneSpawn{0, 0, 0};
    bool m_pendingZoneHasSpawn = false;
    bool m_zoneSwitchActive = false;
    void updateZoneSwitch();
    te::Vector<DamageNumber> m_damageNumbers;
    te::renderer::SceneCamera m_lastCam;
    const char* m_serverHost = nullptr;
    te::u16 m_serverPort = 7777;
    bool m_serverTcp = false; // --tcp: bo KCP, noi TCP thang (test duong fallback / tunnel adb reverse)
    const char* m_account = "viewer";
    te::net::NetSystem m_net;
    te::framework::MmoClient m_mmo;
    NetBridge m_bridge;
    te::f32 m_netSendAccum = 0.0f;
    te::u32 m_netSnapsY = 0;
    char m_serverHostBuf[128] = {};
    char m_accountBuf[64] = {};
    ClickHook m_clickHook = nullptr;
    void* m_clickUser = nullptr;
    te::renderer::SceneRenderTarget m_lastScreen;
    te::u32 m_lastW = 0, m_lastH = 0;
    // placements + remote
    const char* m_placementsPath = nullptr;
    bool m_placementsDone = false;
    te::framework::PlacementTable m_placements;
    te::Vector<te::world::Entity> m_placed;
    const char* m_remoteHost = nullptr;
    te::u16 m_remotePort = 0;
    const char* m_remoteName = "viewer";
    te::framework::RemoteClient m_remote;
    te::f32 m_remoteStatAccum = 0.0f;
    te::u32 m_remoteCmds = 0;
    void updateRemote(te::f32 dt);
    void sendRemoteStat();
    void loadPlacements();
    te::float3 m_goto;
    bool m_hasGoto = false;
    te::u32 m_frame = 0;
    struct QuestEntry {
        te::u32 id;
        te::world::QuestInfo info;
    };
    te::Vector<QuestEntry> m_questTable; // --quests id=stage
    te::world::NpcQuestSource m_questSrc{te::world::NpcQuestMode::Window};
    static te::world::QuestInfo queryQuest(void* user, te::u32 id);
    te::Vector<te::resource::AssetId> m_clips; // clip cua scene 1 (de F2 doi)
    te::u32 m_clipCursor = 0;
    te::renderer::SceneHandle m_scene1; // scene cua zone chinh (anim/HUD)
    // moi truong zone (ZoneEnv): blob env/<zone> cua scene 1, danh gia moi frame -> m_light (envMode)
    te::Vector<te::u8> m_envBlob;
    bool m_hasEnv = false;
    te::f32 m_hourSpeed = 0.0f;
    te::renderer::ZoneEnvResult m_envResult;
    te::renderer::ZoneEnvInput m_envInput;
    te::renderer::SceneLighting m_light;
    void refreshEnvironment();
    struct GradeLut {
        te::resource::AssetId id;
        te::rhi::TextureHandle texture;
    };
    te::Vector<GradeLut> m_gradeLuts;
    te::rhi::TextureHandle gradeLut(te::rhi::CommandList* cmd, te::resource::AssetId id);
    void clearGradeLuts();
    te::vfx::VfxInstance m_weatherFx;
    te::renderer::ZoneWeather m_fxWeather = te::renderer::ZoneWeather::Clear;
    bool m_weatherWarned = false;
    void updateWeatherFx(const te::renderer::SceneCamera& cam);
    te::rhi::TextureHandle m_depth;
    te::rhi::TextureHandle m_msaaColor; // r.msaa > 1
    te::rhi::TextureHandle m_sceneColor; // r.renderScale < 1: scene ve vao day roi ScreenBlit len swapchain
    te::renderer::ScreenBlit m_blit;
    te::renderer::QualityGovernor m_governor; // do phan giai dong theo ms/frame + nhiet + RSS (r.governor)
    te::platform::ThermalStatus m_thermal = te::platform::ThermalStatus::Unknown;
    te::u64 m_rssNow = 0;
    te::f32 m_scale = 1.0f;
    te::u32 m_sceneW = 0, m_sceneH = 0; // kich thuoc scene (logic x scale)
    te::u32 m_samples = 1;
    te::u32 m_depthW = 0, m_depthH = 0;
    te::f32 m_near = 0.5f;
    bool m_autoRotate = true;
};
