// Sample 10 (host desktop): xem scene da cook. te_cooker --input <glb> --output cooked --source-class reference
// roi: sample_10_scene_viewer --pak cooked/008_SZ.pak --scene 008_SZ [--sync] [--walk] [--frames N] [--screenshot x.ppm]
//      [--pak them.pak ...] [--scene2 <ten>] (frame 60 them zone, frame 120 go zone dau) [--budget-mb N] (cache GPU) [--hlod-scale S | --no-hlod]
//      [--pak-mode mapped|stream|memory] (cach mo pak; mac dinh mmap) [--no-priority] [--near-dist N] (uu tien nap theo khoang cach)
//      [--manifest cooked/<ten>.manifest] (bo pak theo zone: chi mount pak zone can; --scene2 mount/go pak theo zone)
//      [--hot-reload] (theo doi file pak/manifest; cook lai trong luc chay -> asset doi tu nap lai)
//      [--anim <clip>|none] [--anim-speed S] (scene skinned: phat clip "animations/<scene>/<clip>"; mac dinh clip dau; F2 doi clip)
//      [--dist-scale S] (khoang cach orbit ban dau = ban kinh canh x S; mac dinh zone 0.55, nhan vat 2.2)
//      [--no-npc] (khong them NPC tu bang spawn "spawns/<scene>" du pak co)
//      [--target x,y,z] (tam orbit / cho dung ban dau thay vi tam canh; soi NPC: --target -66,3,52 --dist-scale 0.02)
//      [--quests window|none|all|id=a|c|s[m],...] (trang thai nhiem vu gia lap cho dieu kien hien NPC; mac dinh window)
//      [--verbose] (log Debug: vi tri moi NPC da them...)
// Phim: chuot trai keo = xoay, lan chuot/Q/E = zoom, W/S = tien/lui, A/D = trai/phai, Space = tu xoay, F1 = orbit/di bo.
#include "sample_util.h"
#include "viewer_app.h"

#include <te/platform/platform.h>
#include <te/platform/window.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace te;
using namespace te::rhi;

int main(int argc, char** argv) {
    setLogLevel(LogLevel::Info);
    u64 maxFrames = 0;
    const char* screenshotPath = nullptr;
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
    float3 target;
    const char* animName = nullptr;
    f32 animSpeed = 1.0f;
    f32 distScale = 0.0f;
    f32 nearDist = 40.0f;
    const char* sceneName = "008_SZ";
    bool vsync = true;
    bool startWalk = false;
    bool syncLoad = false;
    for (int i = 1; i < argc; ++i) {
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
        } else if (std::strcmp(argv[i], "--near-dist") == 0 && i + 1 < argc) {
            nearDist = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--anim") == 0 && i + 1 < argc) {
            animName = argv[++i];
        } else if (std::strcmp(argv[i], "--anim-speed") == 0 && i + 1 < argc) {
            animSpeed = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--dist-scale") == 0 && i + 1 < argc) {
            distScale = static_cast<f32>(std::atof(argv[++i]));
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
    app.setHlodScale(hlodScale);
    app.setPakMode(pakMode);
    app.setLoadPriority(loadPriority, nearDist);
    app.setHotReload(hotReload);
    app.setAnimation(animName, animSpeed);
    app.setDistanceScale(distScale);
    app.setNpc(npc);
    app.setQuests(quests);
    if (hasTarget) app.setTarget(target);
    const bool ok = manifestPath ? app.initWithManifest(dev, manifestPath, sceneName)
                                 : app.init(dev, Span<const char* const>(pakPaths, pakCount ? pakCount : 1u), sceneName);
    if (!ok) {
        host.shutdown();
        return 1;
    }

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
        const platform::InputState& in = window.input();
        ViewerInput vi;
        if (in.mouseDown[0]) {
            vi.orbitDx = -in.mouseDx * 0.005f;
            vi.orbitDy = in.mouseDy * 0.005f;
        }
        vi.zoom = in.wheel;
        auto key = [&](platform::KeyCode k) { return in.keyDown[static_cast<usize>(k)]; };
        auto pressed = [&](platform::KeyCode k) { return in.keyPressed[static_cast<usize>(k)]; };
        vi.panForward = (key(platform::KeyCode::W) ? 1.0f : 0.0f) - (key(platform::KeyCode::S) ? 1.0f : 0.0f);
        vi.panRight = (key(platform::KeyCode::D) ? 1.0f : 0.0f) - (key(platform::KeyCode::A) ? 1.0f : 0.0f);
        if (key(platform::KeyCode::Q)) vi.zoom -= 0.3f;
        if (key(platform::KeyCode::E)) vi.zoom += 0.3f;
        vi.toggleAutoRotate = pressed(platform::KeyCode::Space);
        vi.toggleWalk = pressed(platform::KeyCode::F1) || startWalk;
        vi.nextAnim = pressed(platform::KeyCode::F2);
        startWalk = false;
        app.render(window.pixelWidth(), window.pixelHeight(), dt, static_cast<f32>(clock.elapsed), vi);
        if (screenshotPath && clock.frameIndex == 60) {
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
    app.shutdown();
    host.shutdown();
    TE_LOG_INFO("sample", "done: %llu frame", static_cast<unsigned long long>(clock.frameIndex));
    return 0;
}
