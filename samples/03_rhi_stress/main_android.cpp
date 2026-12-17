// Sample 03 (host Android): GameActivity -> AndroidHost -> Vulkan; chay vong tron 3 mode, moi mode
// kFramesPerMode frame roi log ket qua (adb logcat -s stress). vsync tat de do throughput.
#include "stress_app.h"

#include <te/platform/android_host.h>

#include "sample_android.h"
#include <te/platform/platform.h>

#include <game-activity/native_app_glue/android_native_app_glue.h>

#include <cstdio>

using namespace te;
using namespace te::rhi;

namespace {

constexpr u32 kObjects = 10000;
constexpr u32 kFramesPerMode = 300;

struct State {
    platform::AndroidHost* host = nullptr;
    Device* dev = nullptr;
    StressApp app;
    StressBench bench;
    bool appReady = false;

    void create() {
        destroy();
        DeviceDesc dd;
        dd.backend = sample::androidBackend(); // setprop debug.tengine.backend gles3
        dd.nativeWindow = host->window();
        dd.width = host->width();
        dd.height = host->height();
        dd.enableValidation = false;
        dd.vsync = false; // benchmark; MAILBOX/IMMEDIATE neu co, khong thi FIFO
        char cachePath[512];
        std::snprintf(cachePath, sizeof(cachePath), "%s/te_pipeline_cache.bin", host->internalDataPath());
        dd.pipelineCachePath = cachePath;
        dd.androidJniEnv = host->jniEnv(); // Swappy frame pacing (chi khi vsync)
        dd.androidActivity = host->javaActivity();
        dev = createDevice(dd);
        if (!dev) {
            TE_LOG_ERROR("sample", "Khong tao duoc device");
            return;
        }
        TE_LOG_INFO("sample", "GPU: %s | %s", dev->caps().gpuName, dev->caps().driverInfo);
        appReady = app.init(dev, kObjects);
        if (appReady) {
            app.setMode(StressMode::DynamicUbo);
            bench = StressBench{};
            bench.beginMode();
        }
    }
    void destroy() {
        if (appReady) {
            app.shutdown();
            appReady = false;
        }
        if (dev) {
            destroyDevice(dev);
            dev = nullptr;
        }
    }
    void nextMode() {
        bench.report(app.mode(), app.objectCount());
        StressMode m = app.mode();
        do {
            m = static_cast<StressMode>((static_cast<u32>(m) + 1) % static_cast<u32>(StressMode::Count));
        } while (!app.modeSupported(m));
        app.setMode(m);
        bench.resetMode(m);
        bench.beginMode();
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
    State st;
    st.host = &host;
    host.setEventHandler(&State::onEvent, &st);
    FrameClock clock;
    clock.start();
    Stopwatch frameSw;

    for (;;) {
        const bool idle = !host.hasSurface() || !host.isResumed() || !st.appReady;
        if (!host.pollEvents(idle)) {
            break;
        }
        if (!st.appReady || !host.hasSurface() || !host.isResumed()) {
            frameSw.reset();
            continue;
        }
        clock.tick();
        if (!st.dev->beginFrame()) {
            continue;
        }
        st.app.render(host.width(), host.height(), static_cast<f32>(clock.elapsed));
        if (clock.frameIndex == 60) {
            char path[512];
            std::snprintf(path, sizeof(path), "%s/te_screenshot.ppm", host.internalDataPath());
            st.app.saveScreenshotPpm(path);
        }
        st.dev->endFrame();
        st.bench.add(st.app.mode(), frameSw.elapsedMs(), st.app.lastStats());
        frameSw.reset();
        if (st.bench.framesInMode >= kFramesPerMode) {
            st.nextMode();
        }
    }
    st.destroy();
    TE_LOG_INFO("sample", "android_main ket thuc sau %llu frame", static_cast<unsigned long long>(clock.frameIndex));
}
