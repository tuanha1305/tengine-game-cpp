// Sample 10 (host Android): GameActivity -> AndroidHost -> Vulkan/GLES3; nap pak tu APK assets (flavor "viewer"
// dong goi thu muc cooked/ cua repo; .pak de noCompress nen mmap thang tu APK qua fd + offset, fallback copy),
// camera orbit tu xoay, screenshot frame 60 vao files/te_screenshot.ppm,
// log stats moi 120 frame (adb logcat -s sample:V renderer:V resource:V vk:V gles:V).
#include "viewer_app.h"
#if TE_TOWN
#include "town_app.h" // te_sample_20_town: dam dong + UI thi tran (flavor "town")
#endif

#include <te/platform/android_host.h>

#include "sample_android.h"
#include <te/core/analytics.h>
#include <te/core/crash.h>
#include <te/core/cvar.h>
#include <te/renderer/quality.h>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/sysinfo.h>
#include <sys/system_properties.h>
#include <te/platform/platform.h>

#include <android/asset_manager.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>

#include <cmath>
#include <cstdio>

using namespace te;
using namespace te::rhi;

namespace {

constexpr const char* kPakAsset = "008_SZ.pak";
constexpr const char* kManifestAsset = "zones.manifest"; // bo pak theo zone (te_cooker nhieu --input)
constexpr const char* kDefaultScene = "008_SZ"; // setprop debug.tengine.scene <ten> de doi

// Opener cho ResourceSystem: pak nam trong APK (noCompress) -> fd + offset.
bool openPakInApk(void* user, const char* name, platform::FileHandle& file, u64& offset, u64& size) {
    AAssetManager* am = static_cast<AAssetManager*>(user);
    AAsset* a = AAssetManager_open(am, name, AASSET_MODE_RANDOM);
    if (!a) {
        return false;
    }
    off64_t start = 0, length = 0;
    const int fd = AAsset_openFileDescriptor64(a, &start, &length);
    AAsset_close(a);
    u64 fileSize = 0;
    if (fd < 0 || !platform::fileFromPosixFd(fd, file, fileSize)) {
        return false;
    }
    offset = static_cast<u64>(start);
    size = static_cast<u64>(length);
    return true;
}

bool readAsset(AAssetManager* am, const char* name, Vector<u8>& out) {
    AAsset* a = AAssetManager_open(am, name, AASSET_MODE_BUFFER);
    if (!a) {
        TE_LOG_ERROR("sample", "Khong co asset '%s' trong APK (cook 008_SZ vao cooked/ roi build lai)", name);
        return false;
    }
    const off64_t len = AAsset_getLength64(a);
    out.resize(static_cast<usize>(len));
    const int got = AAsset_read(a, out.data(), static_cast<size_t>(len));
    AAsset_close(a);
    if (got < 0 || static_cast<off64_t>(got) != len) {
        TE_LOG_ERROR("sample", "Doc asset '%s' loi (%d/%lld)", name, got, static_cast<long long>(len));
        return false;
    }
    return true;
}

struct State {
    platform::AndroidHost* host = nullptr;
    Device* dev = nullptr;
    ViewerApp app;
#if TE_TOWN
    TownApp town;
#endif
    bool appReady = false;

    void create() {
        destroy();
#if TE_TOWN
        town.configure(app);
#endif
        DeviceDesc dd;
        dd.backend = sample::androidBackend(); // setprop debug.tengine.backend gles3
        char sceneProp[PROP_VALUE_MAX] = {};
        const char* kScene = sample::androidScene(sceneProp, kDefaultScene);
        dd.nativeWindow = host->window();
        dd.width = host->width();
        dd.height = host->height();
        dd.enableValidation = false;
        dd.vsync = true;
        char cachePath[512];
        std::snprintf(cachePath, sizeof(cachePath), "%s/te_pipeline_cache.bin", host->internalDataPath());
        dd.pipelineCachePath = cachePath;
        dd.androidJniEnv = host->jniEnv();
        dd.androidActivity = host->javaActivity();
        dev = createDevice(dd);
        if (!dev) {
            TE_LOG_ERROR("sample", "Khong tao duoc device");
            return;
        }
        TE_LOG_INFO("sample", "GPU: %s | %s | astc=%d", dev->caps().gpuName, dev->caps().driverInfo,
                    dev->caps().astc ? 1 : 0);
        {
            // Tier: setprop debug.tengine.tier low|mid|high; mac dinh goi y theo RAM (sysinfo) + backend (GLES3 -> Low) + ten GPU
            // (sau khi tao device, truoc khi init renderer: sampler/MSAA doc luc init).
            // Preset ghi de r.shadow/r.msaa/r.anisotropy/r.terrainDetail/r.cellBudget truoc khi init renderer.
            char tierProp[PROP_VALUE_MAX] = {};
            renderer::QualityTier tier = renderer::QualityTier::Mid;
            struct sysinfo si;
            const u64 ram = sysinfo(&si) == 0 ? static_cast<u64>(si.totalram) * si.mem_unit : 0;
            tier = renderer::suggestQualityTier(ram, dev->caps()); // + ten GPU yeu (Adreno 61x...) -> Low
            if (__system_property_get("debug.tengine.tier", tierProp) > 0 && tierProp[0] != '\0') {
                if (!renderer::parseQualityTier(tierProp, tier)) {
                    TE_LOG_WARN("sample", "debug.tengine.tier '%s' khong hop le (low|mid|high)", tierProp);
                }
            }
            TE_LOG_INFO("sample", "quality tier %s (RAM %.1f GB, backend %s, GPU %s%s)", renderer::qualityTierName(tier),
                        static_cast<double>(ram) / 1073741824.0, rhi::backendName(dd.backend), dev->caps().gpuName,
                        renderer::isLowTierGpu(dev->caps().gpuName) ? " = nhom yeu" : "");
            renderer::applyQualityTier(tier);
            // setprop debug.tengine.cvars "r.renderScale=0.6,r.viewDistance=200": ghi de CVar sau preset tier (do thu nghiem).
            char cvarsProp[PROP_VALUE_MAX] = {};
            if (__system_property_get("debug.tengine.cvars", cvarsProp) > 0 && cvarsProp[0] != '\0') {
                char* save = nullptr;
                for (char* tok = strtok_r(cvarsProp, ",; ", &save); tok; tok = strtok_r(nullptr, ",; ", &save)) {
                    char* eq = std::strchr(tok, '=');
                    if (!eq) {
                        TE_LOG_WARN("sample", "debug.tengine.cvars: bo qua '%s' (can ten=gia_tri)", tok);
                        continue;
                    }
                    *eq = '\0';
                    if (CVarRegistry::set(tok, eq + 1)) {
                        TE_LOG_INFO("sample", "cvar %s = %s (debug.tengine.cvars)", tok, eq + 1);
                    } else {
                        TE_LOG_WARN("sample", "debug.tengine.cvars: khong dat duoc %s=%s", tok, eq + 1);
                    }
                }
            }
            // setprop debug.tengine.hud 0 / debug.tengine.ui 0: tat HUD+hinh debug / UI (do GPU tung pass)
            static char character[PROP_VALUE_MAX] = {};
            if (__system_property_get("debug.tengine.character", character) > 0) app.setCharacter(character);
            char hudProp[PROP_VALUE_MAX] = {};
            if (__system_property_get("debug.tengine.hud", hudProp) > 0 && hudProp[0] == '0') {
                app.setHud(false, false);
            }
            char uiProp[PROP_VALUE_MAX] = {};
            if (__system_property_get("debug.tengine.ui", uiProp) > 0 && uiProp[0] == '0') {
                app.setUi(false);
            }
            char crashProp[PROP_VALUE_MAX] = {};
            if (__system_property_get("debug.tengine.crashtest", crashProp) > 0 && crashProp[0] == '1') {
                app.setCrashTest(true); // frame 30 crash co y -> te_crash.txt; lan sau log "crash report lan truoc"
            }
            char soakProp[PROP_VALUE_MAX] = {};
            if (__system_property_get("debug.tengine.soak", soakProp) > 0 && soakProp[0] == '1') {
                app.setSoak(true); // setprop debug.tengine.soak 1: camera di vong quanh zone + log soak moi 600 frame
            }
            // setprop debug.tengine.server 192.168.0.10:7788 (+ debug.tengine.account ten): ket noi te_devserver qua WiFi
            static char serverProp[PROP_VALUE_MAX] = {};
            static char accountProp[PROP_VALUE_MAX] = {};
            if (__system_property_get("debug.tengine.server", serverProp) > 0 && serverProp[0] != '\0') {
                u16 port = 7777;
                if (char* colon = std::strrchr(serverProp, ':')) {
                    *colon = '\0';
                    port = static_cast<u16>(std::atoi(colon + 1));
                }
                __system_property_get("debug.tengine.account", accountProp);
                char tcpProp[PROP_VALUE_MAX] = {};
                const bool tcp = __system_property_get("debug.tengine.tcp", tcpProp) > 0 && tcpProp[0] == '1';
                app.setServer(serverProp, port, accountProp[0] ? accountProp : "redmi", tcp); // debug.tengine.tcp 1: TCP thang (adb reverse)
            }
            // setprop debug.tengine.remote 127.0.0.1:7790 (adb reverse tcp:7790 tcp:7790): device remote toi te_editor
            static char remoteProp[PROP_VALUE_MAX] = {};
            if (__system_property_get("debug.tengine.remote", remoteProp) > 0 && remoteProp[0] != '\0') {
                u16 rport = 7790;
                if (char* colon = std::strrchr(remoteProp, ':')) {
                    *colon = '\0';
                    rport = static_cast<u16>(std::atoi(colon + 1));
                }
                app.setRemote(remoteProp, rport, accountProp[0] ? accountProp : "android");
            }
        }
        Stopwatch sw;
        AAssetManager* am = host->app()->activity->assetManager;
        // Co manifest (bo pak theo zone) -> chi mount pak zone can, mo qua fd trong APK.
        Vector<u8> manifest(systemAllocator(), MemTag::Game);
        if (AAsset* ma = AAssetManager_open(am, kManifestAsset, AASSET_MODE_BUFFER)) {
            AAsset_close(ma);
            if (readAsset(am, kManifestAsset, manifest)) {
                appReady = app.initWithManifestMemory(dev, manifest.span(), &openPakInApk, am, kScene);
                TE_LOG_INFO("sample", "scene '%s' (debug.tengine.scene)", kScene);
                TE_LOG_INFO("sample", "manifest %s: nap scene + GPU: %.0f ms", kManifestAsset, sw.elapsedMs());
                townInit();
                return;
            }
        }
        // Khong co manifest: 1 pak. Uu tien mmap thang tu APK (asset khong nen -> co fd + offset); khong duoc thi copy.
        platform::FileHandle fh;
        u64 fileSize = 0;
        off64_t start = 0, length = 0;
        if (AAsset* a = AAssetManager_open(am, kPakAsset, AASSET_MODE_RANDOM)) {
            const int fd = AAsset_openFileDescriptor64(a, &start, &length);
            AAsset_close(a);
            if (fd >= 0 && !platform::fileFromPosixFd(fd, fh, fileSize)) {
                fh = platform::FileHandle{};
            }
        }
        if (fh.isValid()) {
            TE_LOG_INFO("sample", "asset %s: %.1f MB trong APK (offset %lld), mmap", kPakAsset,
                        static_cast<double>(length) / 1e6, static_cast<long long>(start));
            appReady = app.initFromFile(dev, fh, static_cast<u64>(start), static_cast<u64>(length), kScene);
        } else {
            Vector<u8> pak(systemAllocator(), MemTag::Game);
            if (!readAsset(am, kPakAsset, pak)) {
                return;
            }
            TE_LOG_INFO("sample", "asset %s: %.1f MB, doc %.0f ms (asset bi nen -> copy)", kPakAsset,
                        static_cast<double>(pak.size()) / 1e6, sw.elapsedMs());
            appReady = app.initFromMemory(dev, pak.span(), kScene);
        }
        TE_LOG_INFO("sample", "nap scene + GPU: %.0f ms", sw.elapsedMs());
        townInit();
    }
    void townInit() {
#if TE_TOWN
        if (!appReady) return;
        TownConfig tc; // setprop debug.tengine.crowd 40: so nguoi dam dong (mac dinh 60)
        char crowdProp[PROP_VALUE_MAX] = {};
        if (__system_property_get("debug.tengine.crowd", crowdProp) > 0 && crowdProp[0] != '\0') {
            tc.crowd = static_cast<u32>(std::atoi(crowdProp));
            tc.crowdExplicit = true;
        }
        char autoProp[PROP_VALUE_MAX] = {}; // setprop debug.tengine.autoplay 1: soak vertical slice (tu choi)
        tc.autoplay = __system_property_get("debug.tengine.autoplay", autoProp) > 0 && autoProp[0] == '1';
        town.init(app, tc);
#endif
    }
    void destroy() {
        if (appReady) {
#if TE_TOWN
            town.shutdown();
#endif
            app.shutdown();
            appReady = false;
        }
        if (dev) {
            destroyDevice(dev);
            dev = nullptr;
        }
    }
    static void onEvent(void* user, platform::AndroidEvent e) {
        State& st = *static_cast<State*>(user);
        switch (e) {
        case platform::AndroidEvent::SurfaceReady: st.create(); break;
        case platform::AndroidEvent::SurfaceLost: st.destroy(); break;
        case platform::AndroidEvent::SurfaceResized:
            if (st.dev) {
                st.dev->resize(st.host->width(), st.host->height());
            }
            break;
        case platform::AndroidEvent::LowMemory: TE_LOG_WARN("sample", "low memory"); break;
        case platform::AndroidEvent::Destroy: st.destroy(); break;
        default: break;
        }
    }
};

} // namespace

extern "C" void android_main(android_app* androidApp) {
    setLogLevel(LogLevel::Info);
    platform::AndroidHost host(androidApp);
    {
        // Crash report: <internalDataPath>/te_crash.txt (SIGSEGV... -> backtrace + log gan nhat, roi tombstone nhu thuong);
        // lan chay sau doc + log + analytics (te_analytics.jsonl cung thu muc). setprop debug.tengine.crashtest 1 de thu.
        static char crashPath[512], analyticsPath[512];
        std::snprintf(crashPath, sizeof(crashPath), "%s/te_crash.txt", host.internalDataPath());
        std::snprintf(analyticsPath, sizeof(analyticsPath), "%s/te_analytics.jsonl", host.internalDataPath());
        crash::CrashConfig cc;
        cc.reportPath = crashPath;
        cc.appVersion = "0.1.0";
        crash::install(cc);
        analytics::setSessionId(static_cast<u64>(time(nullptr)));
        analytics::setFileSink(analyticsPath);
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
            const char* bt = std::strstr(txt, "backtrace (");
            if (bt) {
                // 6 khung dau ra logcat (symbolize: ndk-stack / addr2line voi .so co symbol)
                char head[1024];
                std::snprintf(head, sizeof(head), "%s", bt);
                u32 n = 0;
                for (char* p = head; *p; ++p) {
                    if (*p == '\n' && ++n >= 7) {
                        *p = '\0';
                        break;
                    }
                }
                TE_LOG_WARN("sample", "%s", head);
            }
            const analytics::Field cf[] = {analytics::fieldStr("reason", line), analytics::fieldInt("bytes", static_cast<i64>(rep.size() - 1))};
            analytics::emit("crash_report", Span<const analytics::Field>(cf, 2));
        }
        const platform::DeviceInfo di = platform::queryDeviceInfo();
        const analytics::Field f[] = {analytics::fieldStr("platform", di.platformName), analytics::fieldInt("cores", di.logicalCores),
                                      analytics::fieldInt("ram_mb", static_cast<i64>(di.totalRamBytes >> 20)), analytics::fieldStr("version", "0.1.0")};
        analytics::emit("session_start", Span<const analytics::Field>(f, 4));
    }
    State st;
    st.host = &host;
    host.setEventHandler(&State::onEvent, &st);
    FrameClock clock;
    clock.start();
    f64 lastT = 0.0;
    Stopwatch statSw;
    u32 statFrames = 0;
    // Cham: 1 ngon keo = xoay (di bo: nhin), 2 ngon pinch = zoom (di bo: len/xuong), 2 ngon keo = di chuyen muc tieu,
    // cham = tu xoay bat/tat, cham doi = orbit <-> di bo.
    platform::TouchGesture gesture;
    f32 touchDrag = 0.0f, touchPan = 0.0f, touchPinch = 0.0f; // cong don 1 luot cham de log

    bool paused = false;
    for (;;) {
        const bool idle = !host.hasSurface() || !host.isResumed() || !st.appReady;
        if (!host.pollEvents(idle)) {
            break;
        }
        if (st.appReady && paused != !host.isResumed()) { // vao/ra nen: tam dung am thanh
            paused = !host.isResumed();
            st.app.setPaused(paused);
        }
        if (!st.appReady || !host.hasSurface() || !host.isResumed()) {
            continue;
        }
        clock.tick();
        const f32 dt = static_cast<f32>(clock.elapsed - lastT);
        lastT = clock.elapsed;
        for (const platform::TouchEvent& te : host.touchEvents()) {
            TE_LOG_DEBUG("sample", "touch ev: id %d phase %d (%.0f, %.0f) t %.3f", te.id, static_cast<int>(te.phase),
                        static_cast<double>(te.x), static_cast<double>(te.y), clock.elapsed);
        }
        gesture.feed(host.touchEvents(), clock.elapsed);
        const platform::TouchGestureFrame g = gesture.take(clock.elapsed);
        ViewerFrameInput vi; // cu chi cham map trong ViewerApp (InputMap, chuan hoa theo kich thuoc man hinh)
        vi.touch = &g;
        vi.touchEvents = host.touchEvents();
        touchDrag += std::fabs(g.dragDx) + std::fabs(g.dragDy);
        touchPan += std::fabs(g.panDx) + std::fabs(g.panDy);
        touchPinch += g.pinch;
        if (g.taps) {
            TE_LOG_INFO("sample", "touch: cham %s", g.taps == 2 ? "doi -> doi orbit/di bo" : "don -> tu xoay");
        }
        if (g.fingers == 0 && (touchDrag > 0.0f || touchPan > 0.0f || touchPinch != 0.0f)) {
            TE_LOG_INFO("sample", "touch: keo %.0f px, pan %.0f px, pinch %.2f", static_cast<double>(touchDrag),
                        static_cast<double>(touchPan), static_cast<double>(touchPinch));
            touchDrag = touchPan = touchPinch = 0.0f;
        }
        // O nhap UI focus -> ban phim ao (GameTextInput); dong bo chu IME <-> o nhap, Enter -> Submit, Back -> bo focus.
        if (host.takeImeDismissed()) st.app.uiKey(ui::UiKey::Escape);
        const bool wantText = st.app.uiWantsText();
        if (wantText != host.softKeyboard()) {
            host.setSoftKeyboard(wantText);
            if (wantText) host.setImeText(st.app.uiFocusedText());
        }
        if (wantText) {
            if (host.takeImeTextChanged()) {
                st.app.uiSetFocusedText(host.imeText());
            } else if (std::strcmp(st.app.uiFocusedText(), host.imeText()) != 0) {
                host.setImeText(st.app.uiFocusedText()); // script doi chu (vd xoa sau khi gui)
            }
            if (host.takeImeEnter()) st.app.uiKey(ui::UiKey::Enter);
        }
        if (!st.dev->beginFrame()) {
            continue;
        }
#if TE_TOWN
        st.town.update(dt);
#endif
        st.app.render(host.width(), host.height(), dt, static_cast<f32>(clock.elapsed), vi);
        if (clock.frameIndex == 60) {
            char path[512];
            std::snprintf(path, sizeof(path), "%s/te_screenshot.ppm", host.internalDataPath());
            st.app.saveScreenshotPpm(path);
        }
        st.dev->endFrame();
        if (++statFrames == 120) {
            TE_LOG_INFO("sample", "%.2f ms/frame", statSw.elapsedMs() / 120.0);
            st.app.logStats();
            statSw.reset();
            statFrames = 0;
        }
    }
    st.destroy();
    TE_LOG_INFO("sample", "android_main ket thuc sau %llu frame", static_cast<unsigned long long>(clock.frameIndex));
}
