// Sample 10 (host desktop): xem scene da cook. te_cooker --input <glb> --output cooked --source-class reference
// roi: sample_10_scene_viewer --pak cooked/008_SZ.pak --scene 008_SZ [--sync] [--walk] [--frames N] [--screenshot x.ppm [--screenshot-frame N]]
//      [--pak them.pak ...] [--scene2 <ten>] (frame 60 chuyen canh: WorldSystem::switchZone, zone dau go khi zone moi san sang) [--budget-mb N] (cache GPU) [--hlod-scale S | --no-hlod]
//      [--pak-mode mapped|stream|memory] (cach mo pak; mac dinh mmap) [--no-priority] [--near-dist N] (uu tien nap theo khoang cach)
//      [--manifest cooked/<ten>.manifest] (bo pak theo zone: chi mount pak zone can; --scene2 mount/go pak theo zone)
//      [--hot-reload] (theo doi file pak/manifest; cook lai trong luc chay -> asset doi tu nap lai)
//      [--anim <clip>|none] [--anim-speed S] (scene skinned: phat clip "animations/<scene>/<clip>"; mac dinh clip dau; F2 doi clip)
//      [--dist-scale S] (khoang cach orbit ban dau = ban kinh canh x S; mac dinh zone 0.55, nhan vat 2.2)
//      [--hour H] [--hour-speed G] [--weather clear|rain|snow|sand|fog] (zone co asset env/<zone> (lacmap))
//      [--event A | --event A,B,T] (slot profile zone event, hoac tron tu A sang B voi T trong [0,1])
//      [--no-npc] (khong them NPC tu bang spawn "spawns/<scene>" du pak co)
//      [--target x,y,z] (tam orbit / cho dung ban dau thay vi tam canh; soi NPC: --target -66,3,52 --dist-scale 0.02)
//      [--eye x,y,z] [--fov DEG] (dat mat va tat tu xoay, Space bat lai; FOV doc, mac dinh 55; demo lacduong 45)
//      [--quests window|none|all|id=a|c|s[m],...] (trang thai nhiem vu gia lap cho dieu kien hien NPC; mac dinh window)
//      [--verbose] (log Debug: vi tri moi NPC da them...)
//      [--player <prefab>|--no-player] (nguoi choi tai tam orbit, camera theo sau, click dat = di toi; mac dinh npc_duanyu1year
//      khi pak co collision/navmesh cua zone) [--goto x,y,z] (tu ra lenh di toi o frame 10)
//      [--debug-view N] (0 tat, 1 normal, 2 albedo, 3 uv, 4 anh sang, 5 LOD, 6 HLOD, 7 bong, 8 probe; CVar r.debugView)
//      [--shadow 0|1|2] (bong dong: 0 blob, 1 CSM 1 cascade caster dong, 2 CSM 2 cascade + caster tinh; CVar r.shadow) [--shadow-res N]
//      [--no-static-shadow] (bo ban do bong tinh bake) [--no-probes] (bo probe SH bake)
//      [--msaa 1|2|4|8] (MSAA pass chinh, mac dinh 4; CVar r.msaa) [--anisotropy N] (loc di huong, mac dinh 8; CVar r.anisotropy)
//      [--no-fog] [--no-tonemap] [--terrain-detail 0|1] (CVar r.fog, r.tonemap, r.terrainDetail)
//      [--crash-test] (frame 30 crash co y -> te_crash.txt; lan chay sau log + analytics crash_report)
//      [--no-governor] (tat do phan giai dong r.dynamicScale; --cvar r.governorTargetMs=20 de ep ha)
//      [--tier low|mid|high] (preset CVar tier: bong, MSAA, anisotropy, terrain, r.cellBudget, r.renderScale, r.viewDistance,
//       r.hlodScale; ap truoc cac co le) [--cell-budget N] [--render-scale 0.5..1] [--view-distance m] [--cvar ten=gia_tri]
//      [--soak] (camera di vong quanh zone, --scene2 them/go moi 600 frame, log RSS/GPU moi 600 frame; dung voi --frames N --no-vsync)
//      [--no-hud] (tat overlay stats) [--no-shapes] (tat capsule/duong di debug 3D) [--no-audio] (khong mo thiet bi am thanh)
//      [--script <file.luau>] (chay file Luau ngoai, hot-reload khi file doi; module "scripts/viewer" trong pak luon tu nap)
//      [--server host[:port]] [--account <ten>] [--tcp] (ket noi te_devserver: nguoi choi gui MoveInput 20 Hz, entity khac noi suy;
//       --tcp bo KCP noi TCP thang; Tab = doi muc tieu, 1/2/3 = cast ky nang; scripts/combat.luau dinh nghia ky nang + VFX)
//      [--placements <file>] (bang dat object cua editor, framework/placements.h) [--remote host[:7790]] (noi te_editor: stat/cvar/goto/script)
//      te_editor (tools/editor, cung CLI): them panel ImGui (F10), DevServer trong tien trinh, device remote
//      [--no-ui] (tat te::ui; mac dinh mo man hinh "ui/viewer" + font "fonts/default" neu pak co: cook --ui samples/10_scene_viewer/ui --font <ttf>)
//      [--no-vfx] [--vfx-half 0|1|2] (hat ve 1/2 do phan giai: tat/bat/tu dong theo fill) [--vfx-budget F] (ngan sach fill, so lan man hinh; mac dinh 2)
// Phim: chuot trai keo = xoay, click = di toi, lan chuot/Q/E = zoom, W/S = tien/lui, A/D = trai/phai, Space = tu xoay, F1 = orbit/di bo,
//       F2 = clip, F3 = debug view, F4 = HUD, F5 = hinh debug.
#include "sample_util.h"
#include "viewer_app.h"
#if TE_TOWN
#include "town_app.h" // sample_20_town: dam dong + UI thi tran (samples/20_town)
#endif
#if TE_EDITOR
#include <te/editor/editor.h>
#endif

#include <te/core/analytics.h>
#include <te/core/crash.h>
#include <te/core/cvar.h>
#include <te/renderer/quality.h>
#include <te/platform/platform.h>
#include <te/platform/window.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

using namespace te;
using namespace te::rhi;

int main(int argc, char** argv) {
    setLogLevel(LogLevel::Info);
    // Crash report: te_crash.txt trong thu muc chay; report lan truoc -> log + analytics (file te_analytics.jsonl)
    {
        crash::CrashConfig cc;
        cc.reportPath = "te_crash.txt";
        cc.appVersion = "0.1.0";
        crash::install(cc);
        analytics::setSessionId(static_cast<u64>(std::time(nullptr)));
        analytics::setFileSink("te_analytics.jsonl");
        Vector<u8> rep;
        if (crash::takePendingReport(nullptr, rep)) {
            rep.pushBack(0);
            const char* txt = reinterpret_cast<const char*>(rep.data());
            const char* reason = std::strstr(txt, "reason: ");
            char line[128] = "?";
            if (reason) {
                std::snprintf(line, sizeof(line), "%s", reason + 8);
                if (char* nl = std::strchr(line, '\n')) *nl = '\0';
            }
            TE_LOG_WARN("sample", "crash report lan truoc (%u byte): %s", static_cast<u32>(rep.size() - 1), line);
            const analytics::Field f[] = {analytics::fieldStr("reason", line), analytics::fieldInt("bytes", static_cast<i64>(rep.size() - 1))};
            analytics::emit("crash_report", Span<const analytics::Field>(f, 2));
        }
        const platform::DeviceInfo di = platform::queryDeviceInfo();
        const analytics::Field f[] = {analytics::fieldStr("platform", di.platformName), analytics::fieldInt("cores", di.logicalCores),
                                      analytics::fieldInt("ram_mb", static_cast<i64>(di.totalRamBytes >> 20)), analytics::fieldStr("version", "0.1.0")};
        analytics::emit("session_start", Span<const analytics::Field>(f, 4));
    }
    u64 maxFrames = 0;
    const char* screenshotPath = nullptr;
    te::u64 screenshotFrame = 60; // --screenshot-frame N: chup o frame N (mac dinh 60)
    const char* pakPaths[8] = {"cooked/008_SZ.pak"};
    u32 pakCount = 0; // 0 = mac dinh
    const char* scene2 = nullptr;
    const char* manifestPath = nullptr;
    u32 budgetMb = 0;
    f32 hlodScale = 1.0f;
    resource::PakOpenMode pakMode = resource::PakOpenMode::Auto;
    bool loadPriority = true;
    bool hotReload = false;
    bool npc = true;
    const char* quests = nullptr;
    bool hasTarget = false;
    bool hasEye = false;
    float3 eye;
    f32 fovDeg = 55.0f;
    float3 gotoP;
    bool hud = true, shapes = true, audioOn = true;
    bool crashTest = false;
    const char* scriptPath = nullptr;
    const char* placementsPath = nullptr; // --placements <file> (bang dat object cua editor)
    const char* remoteHost = nullptr;     // --remote host[:port] (RemoteClient toi te_editor)
#if TE_TOWN
    TownConfig townCfg; // --crowd N (so nguoi dam dong, mac dinh 60; 0 khi co --server), --crowd-radius m, --seed n, --autoplay
#endif
    te::u16 remotePort = te::framework::kRemoteDefaultPort;
    char remoteBuf[128] = {};
    const char* serverHost = nullptr;
    u16 serverPort = 7777;
    const char* account = nullptr;
    bool serverTcp = false;
    char serverBuf[128] = {};
    bool uiOn = true;
    bool vfxOn = true;
    int vfxHalf = 0;
    f32 vfxBudget = 2.0f;
    bool hasGoto = false;
    const char* character = nullptr;
    const char* player = "npc_duanyu1year";
    float3 target;
    const char* animName = nullptr;
    f32 animSpeed = 1.0f;
    f32 distScale = 0.0f;
    f32 envHour = 12.0f, envHourSpeed = 0.0f;
    renderer::ZoneWeather envWeather = renderer::ZoneWeather::Clear;
    u32 eventA = 0, eventB = 0;
    f32 eventBlend = 0.0f;
    f32 nearDist = 40.0f;
    const char* sceneName = "008_SZ";
    bool vsync = true;
    bool startWalk = false;
    bool soak = false;
    bool syncLoad = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--screenshot-frame") == 0 && i + 1 < argc) {
            screenshotFrame = static_cast<te::u64>(std::atoi(argv[++i]));
            continue;
        }
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshotPath = argv[++i];
        } else if (std::strcmp(argv[i], "--pak") == 0 && i + 1 < argc) {
            if (pakCount < 8) pakPaths[pakCount++] = argv[++i];
        } else if (std::strcmp(argv[i], "--manifest") == 0 && i + 1 < argc) {
            manifestPath = argv[++i];
        } else if (std::strcmp(argv[i], "--scene2") == 0 && i + 1 < argc) {
            scene2 = argv[++i];
        } else if (std::strcmp(argv[i], "--hlod-scale") == 0 && i + 1 < argc) {
            hlodScale = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--no-hlod") == 0) {
            hlodScale = 0.0f;
        } else if (std::strcmp(argv[i], "--no-priority") == 0) {
            loadPriority = false;
        } else if (std::strcmp(argv[i], "--hot-reload") == 0) {
            hotReload = true;
        } else if (std::strcmp(argv[i], "--no-npc") == 0) {
            npc = false;
        } else if (std::strcmp(argv[i], "--verbose") == 0) {
            setLogLevel(LogLevel::Debug);
        } else if (std::strcmp(argv[i], "--quests") == 0 && i + 1 < argc) {
            quests = argv[++i];
        } else if (std::strcmp(argv[i], "--target") == 0 && i + 1 < argc) {
            hasTarget = std::sscanf(argv[++i], "%f,%f,%f", &target.x, &target.y, &target.z) == 3;
        } else if (std::strcmp(argv[i], "--eye") == 0 && i + 1 < argc) {
            hasEye = std::sscanf(argv[++i], "%f,%f,%f", &eye.x, &eye.y, &eye.z) == 3;
        } else if (std::strcmp(argv[i], "--fov") == 0 && i + 1 < argc) {
            fovDeg = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--goto") == 0 && i + 1 < argc) {
            hasGoto = std::sscanf(argv[++i], "%f,%f,%f", &gotoP.x, &gotoP.y, &gotoP.z) == 3;
        } else if (std::strcmp(argv[i], "--character") == 0 && i + 1 < argc) {
            character = argv[++i];
        } else if (std::strcmp(argv[i], "--player") == 0 && i + 1 < argc) {
            player = argv[++i];
        } else if (std::strcmp(argv[i], "--no-player") == 0) {
            player = nullptr;
        } else if (std::strcmp(argv[i], "--debug-view") == 0 && i + 1 < argc) {
            if (CVar* cv = CVarRegistry::find("r.debugView")) cv->setInt(std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--shadow") == 0 && i + 1 < argc) {
            if (CVar* cv = CVarRegistry::find("r.shadow")) cv->setInt(std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--shadow-res") == 0 && i + 1 < argc) {
            if (CVar* cv = CVarRegistry::find("r.shadowRes")) cv->setInt(std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--no-static-shadow") == 0) {
            if (CVar* cv = CVarRegistry::find("r.shadowStatic")) cv->setBool(false);
        } else if (std::strcmp(argv[i], "--no-probes") == 0) {
            if (CVar* cv = CVarRegistry::find("r.probes")) cv->setBool(false);
        } else if (std::strcmp(argv[i], "--msaa") == 0 && i + 1 < argc) {
            if (CVar* cv = CVarRegistry::find("r.msaa")) cv->setInt(std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--anisotropy") == 0 && i + 1 < argc) {
            if (CVar* cv = CVarRegistry::find("r.anisotropy")) cv->setInt(std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--crash-test") == 0) {
            crashTest = true; // frame 30 ghi null -> te_crash.txt; chay lai se log "crash report lan truoc"
        } else if (std::strcmp(argv[i], "--no-governor") == 0) {
            CVarRegistry::set("r.governor", "0"); // tat do phan giai dong (do dac co dinh)
        } else if (std::strcmp(argv[i], "--tier") == 0 && i + 1 < argc) {
            renderer::QualityTier t;
            if (renderer::parseQualityTier(argv[++i], t)) {
                renderer::applyQualityTier(t);
            } else {
                std::fprintf(stderr, "--tier: low|mid|high\n");
                return 2;
            }
        } else if (std::strcmp(argv[i], "--cell-budget") == 0 && i + 1 < argc) {
            if (CVar* cv = CVarRegistry::find("r.cellBudget")) cv->setInt(std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--render-scale") == 0 && i + 1 < argc) {
            if (CVar* cv = CVarRegistry::find("r.renderScale")) cv->setFromString(argv[++i]);
        } else if (std::strcmp(argv[i], "--view-distance") == 0 && i + 1 < argc) {
            if (CVar* cv = CVarRegistry::find("r.viewDistance")) cv->setFromString(argv[++i]);
        } else if (std::strcmp(argv[i], "--cvar") == 0 && i + 1 < argc) {
            // --cvar r.hlodScale=0.5 : dat CVar bat ky (sau --tier de ghi de preset)
            const char* kv = argv[++i];
            const char* eq = std::strchr(kv, '=');
            if (!eq) {
                std::fprintf(stderr, "--cvar: can dang ten=gia_tri\n");
                return 2;
            }
            char name[96] = {};
            const usize len = static_cast<usize>(eq - kv) < sizeof(name) - 1 ? static_cast<usize>(eq - kv) : sizeof(name) - 1;
            std::memcpy(name, kv, len);
            if (!CVarRegistry::set(name, eq + 1)) {
                std::fprintf(stderr, "--cvar: khong dat duoc '%s'\n", kv);
                return 2;
            }
        } else if (std::strcmp(argv[i], "--soak") == 0) {
            soak = true;
        } else if (std::strcmp(argv[i], "--no-fog") == 0) {
            if (CVar* cv = CVarRegistry::find("r.fog")) cv->setBool(false);
        } else if (std::strcmp(argv[i], "--no-tonemap") == 0) {
            if (CVar* cv = CVarRegistry::find("r.tonemap")) cv->setBool(false);
        } else if (std::strcmp(argv[i], "--terrain-detail") == 0 && i + 1 < argc) {
            if (CVar* cv = CVarRegistry::find("r.terrainDetail")) cv->setInt(std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--no-hud") == 0) {
            hud = false;
        } else if (std::strcmp(argv[i], "--no-audio") == 0) {
            audioOn = false;
        } else if (std::strcmp(argv[i], "--placements") == 0 && i + 1 < argc) {
            placementsPath = argv[++i];
#if TE_TOWN
        } else if (std::strcmp(argv[i], "--crowd") == 0 && i + 1 < argc) {
            townCfg.crowd = static_cast<te::u32>(std::atoi(argv[++i]));
            townCfg.crowdExplicit = true;
        } else if (std::strcmp(argv[i], "--autoplay") == 0) {
            townCfg.autoplay = true; // soak vertical slice: tu di lai, vao/ra pho ban, danh boss
        } else if (std::strcmp(argv[i], "--crowd-radius") == 0 && i + 1 < argc) {
            townCfg.crowdRadius = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            townCfg.seed = static_cast<te::u32>(std::atoi(argv[++i]));
#endif
        } else if (std::strcmp(argv[i], "--remote") == 0 && i + 1 < argc) {
            std::snprintf(remoteBuf, sizeof(remoteBuf), "%s", argv[++i]);
            if (char* colon = std::strrchr(remoteBuf, ':')) {
                *colon = '\0';
                remotePort = static_cast<te::u16>(std::atoi(colon + 1));
            }
            remoteHost = remoteBuf;
        } else if (std::strcmp(argv[i], "--script") == 0 && i + 1 < argc) {
            scriptPath = argv[++i];
        } else if (std::strcmp(argv[i], "--server") == 0 && i + 1 < argc) {
            std::snprintf(serverBuf, sizeof(serverBuf), "%s", argv[++i]);
            if (char* colon = std::strrchr(serverBuf, ':')) {
                *colon = '\0';
                serverPort = static_cast<u16>(std::atoi(colon + 1));
            }
            serverHost = serverBuf;
        } else if (std::strcmp(argv[i], "--account") == 0 && i + 1 < argc) {
            account = argv[++i];
        } else if (std::strcmp(argv[i], "--tcp") == 0) {
            serverTcp = true;
        } else if (std::strcmp(argv[i], "--no-ui") == 0) {
            uiOn = false;
        } else if (std::strcmp(argv[i], "--no-vfx") == 0) {
            vfxOn = false;
        } else if (std::strcmp(argv[i], "--vfx-half") == 0 && i + 1 < argc) {
            vfxHalf = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--vfx-budget") == 0 && i + 1 < argc) {
            vfxBudget = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--no-shapes") == 0) {
            shapes = false;
        } else if (std::strcmp(argv[i], "--near-dist") == 0 && i + 1 < argc) {
            nearDist = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--anim") == 0 && i + 1 < argc) {
            animName = argv[++i];
        } else if (std::strcmp(argv[i], "--anim-speed") == 0 && i + 1 < argc) {
            animSpeed = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--dist-scale") == 0 && i + 1 < argc) {
            distScale = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--hour") == 0 && i + 1 < argc) {
            envHour = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--hour-speed") == 0 && i + 1 < argc) {
            envHourSpeed = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--event") == 0) {
            const char* value = i + 1 < argc ? argv[++i] : "";
            char tail;
            if (std::sscanf(value, "%u%c", &eventA, &tail) == 1) {
                eventB = eventA;
                eventBlend = 0.0f;
            } else if (std::sscanf(value, "%u,%u,%f%c", &eventA, &eventB, &eventBlend, &tail) != 3 ||
                       !(eventBlend >= 0.0f && eventBlend <= 1.0f)) {
                std::fprintf(stderr, "--event A | --event A,B,T (0 <= T <= 1)\n");
                return 1;
            }
        } else if (std::strcmp(argv[i], "--weather") == 0 && i + 1 < argc) {
            const char* weather = argv[++i];
            if (!std::strcmp(weather, "rain")) envWeather = renderer::ZoneWeather::Rain;
            else if (!std::strcmp(weather, "snow")) envWeather = renderer::ZoneWeather::Snow;
            else if (!std::strcmp(weather, "sand")) envWeather = renderer::ZoneWeather::Sand;
            else if (!std::strcmp(weather, "fog")) envWeather = renderer::ZoneWeather::Fog;
            else if (!std::strcmp(weather, "clear")) envWeather = renderer::ZoneWeather::Clear;
            else {
                std::fprintf(stderr, "--weather clear|rain|snow|sand|fog\n");
                return 1;
            }
        } else if (std::strcmp(argv[i], "--pak-mode") == 0 && i + 1 < argc) {
            const char* m = argv[++i];
            pakMode = std::strcmp(m, "stream") == 0   ? resource::PakOpenMode::Stream
                      : std::strcmp(m, "memory") == 0 ? resource::PakOpenMode::Memory
                      : std::strcmp(m, "mapped") == 0 ? resource::PakOpenMode::Mapped
                                                      : resource::PakOpenMode::Auto;
        } else if (std::strcmp(argv[i], "--budget-mb") == 0 && i + 1 < argc) {
            budgetMb = static_cast<u32>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--scene") == 0 && i + 1 < argc) {
            sceneName = argv[++i];
        } else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            maxFrames = static_cast<u64>(std::strtoull(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--no-vsync") == 0) {
            vsync = false;
        } else if (std::strcmp(argv[i], "--sync") == 0) {
            syncLoad = true;
        } else if (std::strcmp(argv[i], "--walk") == 0) {
            startWalk = true;
        } else {
            maxFrames = static_cast<u64>(std::strtoull(argv[i], nullptr, 10));
        }
    }

    sample::DesktopHost host;
    if (!host.init("TEngine - 10_scene_viewer", vsync, true)) {
        return 1;
    }
    platform::Window& window = host.window;
    Device* dev = host.dev;

    ViewerApp app;
    app.setSyncLoad(syncLoad);
    app.setGpuBudgetMb(budgetMb);
    app.setStreamScene(scene2);
    app.setSoak(soak);
    app.setCrashTest(crashTest);
    app.setHlodScale(hlodScale);
    app.setPakMode(pakMode);
    app.setLoadPriority(loadPriority, nearDist);
    app.setHotReload(hotReload);
    app.setAnimation(animName, animSpeed);
    app.setDistanceScale(distScale);
    app.setEnvironment(envHour, envWeather, envHourSpeed);
    app.setEvent(eventA, eventB, eventBlend);
    app.setNpc(npc);
    app.setQuests(quests);
    if (hasTarget) app.setTarget(target);
    if (hasEye) app.setEye(eye);
    app.setFovDeg(fovDeg);
    app.setPlayer(player);
    if (player && character) app.setCharacter(character);
    if (hasGoto) app.setGoto(gotoP);
    app.setHud(hud, shapes);
    app.setAudio(audioOn);
    app.setScript(scriptPath);
    if (serverHost) app.setServer(serverHost, serverPort, account, serverTcp);
    if (remoteHost) app.setRemote(remoteHost, remotePort, "desktop");
#if !TE_EDITOR
    if (placementsPath) app.setPlacements(placementsPath); // te_editor: EditorHost giu bang va dat (sua/luu duoc)
#endif
    app.setUi(uiOn);
    app.setVfx(vfxOn, static_cast<u8>(vfxHalf < 0 ? 0 : vfxHalf > 2 ? 2 : vfxHalf), vfxBudget);
#if TE_TOWN
    TownApp town;
    town.configure(app); // man hinh ui/town + module scripts/town thay cho viewer
#endif
    const bool ok = manifestPath ? app.initWithManifest(dev, manifestPath, sceneName)
                                 : app.init(dev, Span<const char* const>(pakPaths, pakCount ? pakCount : 1u), sceneName);
    if (!ok) {
        host.shutdown();
        return 1;
    }
#if TE_TOWN
    town.init(app, townCfg);
#endif

#if TE_EDITOR
    // Editor ImGui (roadmap 64): cung runtime, panel ve len swapchain sau UI cua app. F10 an/hien.
    te::editor::EditorHost editor;
    {
        te::editor::EditorConfig ec;
        ec.zoneName = sceneName;
        ec.placementsPath = placementsPath;
        ec.devServerPort = 7788;
        ec.uiScale = window.pixelHeight() >= 1400 ? 1.5f : 1.0f;
        if (!editor.init(window, dev, ec)) {
            TE_LOG_WARN("sample", "editor: khong khoi tao duoc ImGui -> chay nhu viewer");
        }
    }
    struct EditorGlue { // callback EditorContext -> ViewerApp
        ViewerApp* app;
        platform::Window* win;
        static bool connect(void* u, const char* host, te::u16 port, const char* acc, bool tcp) {
            return static_cast<EditorGlue*>(u)->app->connectServer(host, port, acc, tcp);
        }
        static void disconnect(void* u) { static_cast<EditorGlue*>(u)->app->disconnectServer(); }
        static bool pick(void* u, f32 px, f32 py, float3& hit) {
            auto* g = static_cast<EditorGlue*>(u);
            return g->app->pickGroundScreen(px, py, g->app->lastWidth(), g->app->lastHeight(), hit);
        }
        static void focus(void* u, float3 t) { static_cast<EditorGlue*>(u)->app->focusCamera(t); }
        static void gotoPos(void* u, float3 p) { static_cast<EditorGlue*>(u)->app->gotoPosition(p); }
        static bool runScript(void* u, const char* path) { return static_cast<EditorGlue*>(u)->app->runScriptFile(path); }
        static bool click(void* u, f32 px, f32 py) { return static_cast<EditorGlue*>(u)->editorHost->handleViewportClick(px, py); }
        te::editor::EditorHost* editorHost;
    } glue{&app, &window, &editor};
    if (editor.isInitialized()) app.setClickHook(&EditorGlue::click, &glue);
    bool placementsSpawned = false;
#endif
    FrameClock clock;
    clock.start();
    Stopwatch titleSw;
    u32 framesSinceTitle = 0;
    f64 lastT = 0.0;
    while (window.pollEvents()) {
        clock.tick();
        const f32 dt = static_cast<f32>(clock.elapsed - lastT);
        lastT = clock.elapsed;
        if (window.input().resized) {
            dev->resize(window.pixelWidth(), window.pixelHeight());
        }
        if (window.input().minimized || !dev->beginFrame()) {
            platform::sleepMs(10);
            continue;
        }
        ViewerFrameInput vi; // phim/chuot map trong ViewerApp (InputMap)
        vi.keys = &window.input();
        vi.startWalk = startWalk;
        startWalk = false;
#if TE_EDITOR
        if (editor.isInitialized()) {
            te::editor::EditorContext ec;
            ec.world = &app.world();
            ec.renderer = &app.renderer();
            ec.res = &app.resources();
            ec.script = &app.script();
            ec.mmo = &app.mmo();
            ec.combat = &app.combat();
            ec.camera = app.cameraEntity();
            ec.player = app.playerEntity();
            ec.frameMs = app.frameMs();
            ec.user = &glue;
            ec.connectServer = &EditorGlue::connect;
            ec.disconnectServer = &EditorGlue::disconnect;
            ec.pickGround = &EditorGlue::pick;
            ec.focus = &EditorGlue::focus;
            ec.gotoPos = &EditorGlue::gotoPos;
            ec.runScriptFile = &EditorGlue::runScript;
            editor.setContext(ec);
            editor.update(te::net::nowMs()); // DevServer trong tien trinh + RemoteServer truoc app (MmoClient nhan snapshot moi)
            editor.beginFrame(dt);
            if (!placementsSpawned && app.sceneReady()) {
                placementsSpawned = true;
                const te::u32 n = editor.spawnPlacements();
                if (n) TE_LOG_INFO("sample", "editor: dat %u object tu placements", n);
            }
        }
#endif
#if TE_TOWN
        town.update(dt); // spawn dam dong khi scene san sang, cap nhat di lai, phat town:stats
#endif
        app.render(window.pixelWidth(), window.pixelHeight(), dt, static_cast<f32>(clock.elapsed), vi);
        window.setTextInput(app.uiWantsText()); // o nhap UI focus -> SDL gui chu (InputState::text) frame sau
#if TE_EDITOR
        if (editor.isInitialized()) editor.endFrame(app.screenTarget());
#endif
        if (screenshotPath && clock.frameIndex == screenshotFrame) {
            app.saveScreenshotPpm(screenshotPath);
        }
        dev->endFrame();

        ++framesSinceTitle;
        if (titleSw.elapsedMs() > 500.0) {
            const renderer::SceneRenderStats& s = app.stats();
            char title[200];
            std::snprintf(title, sizeof(title), "TEngine 10_scene_viewer | %.1f fps | %u/%u visible | %u draw | %llu tri | %s",
                          static_cast<double>(framesSinceTitle) / (titleSw.elapsedMs() / 1000.0), s.visible,
                          s.renderables, s.drawCalls, static_cast<unsigned long long>(s.triangles), dev->caps().gpuName);
            window.setTitle(title);
            titleSw.reset();
            framesSinceTitle = 0;
        }
        if (clock.frameIndex % 120 == 0) {
            app.logStats();
        }
        if (maxFrames && clock.frameIndex >= maxFrames) {
            break;
        }
    }
#if TE_EDITOR
    editor.shutdown(); // truoc app: go hook window + ImGui truoc khi device/app di
#endif
#if TE_TOWN
    town.shutdown();
#endif
    app.shutdown();
    host.shutdown();
    TE_LOG_INFO("sample", "done: %llu frame", static_cast<unsigned long long>(clock.frameIndex));
    return 0;
}
