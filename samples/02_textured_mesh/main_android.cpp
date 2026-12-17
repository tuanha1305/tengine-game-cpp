// Sample 02 (host Android): GameActivity -> AndroidHost -> Vulkan device; noi dung trong MeshApp.
// Surface mat (TERM_WINDOW) -> huy app + device ngay trong handler; surface moi -> tao lai.
// Phase 0: tao lai ca device cho don gian/chac chan; Phase 1 chi tao lai swapchain.
#include "mesh_app.h"

#include <te/platform/android_host.h>

#include "sample_android.h"
#include <te/platform/platform.h>

#include <game-activity/native_app_glue/android_native_app_glue.h>

#include <cstdio>

using namespace te;
using namespace te::rhi;

namespace {

struct State {
    platform::AndroidHost* host = nullptr;
    Device* dev = nullptr;
    MeshApp app;
    bool appReady = false;

    void create() {
        destroy();
        DeviceDesc dd;
        dd.backend = sample::androidBackend(); // setprop debug.tengine.backend gles3
        dd.nativeWindow = host->window();
        dd.width = host->width();
        dd.height = host->height();
        dd.enableValidation = false; // bat khi can debug (can layer trong APK)
        dd.vsync = true;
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
        appReady = app.init(dev);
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
    f32 frameAcc = 0.0f;
    u64 targetNs = 0;

    for (;;) {
        // Khong co surface / dang pause / chua san sang -> block cho event, khong dot pin.
        const bool idle = !host.hasSurface() || !host.isResumed() || !st.appReady;
        if (!host.pollEvents(idle)) {
            break;
        }
        if (!st.appReady || !host.hasSurface() || !host.isResumed()) {
            continue;
        }
        clock.tick();
        // Thong ke frame time 120 frame/lan; demo frame pacing: frame 300..600 chay 30 fps roi ve chu ky man hinh.
        frameAcc += clock.delta;
        if (clock.frameIndex % 120 == 0 && clock.frameIndex > 0) {
            TE_LOG_INFO("sample", "frame %llu: trung binh %.2f ms/frame (pacing %d, muc tieu %.2f ms)",
                        static_cast<unsigned long long>(clock.frameIndex), static_cast<f64>(frameAcc) / 120.0 * 1e3,
                        st.dev->caps().framePacing ? 1 : 0, static_cast<f64>(targetNs) / 1e6);
            frameAcc = 0.0f;
        }
        if (clock.frameIndex == 300 || clock.frameIndex == 600) {
            targetNs = clock.frameIndex == 300 ? 33333333ull : st.dev->refreshPeriodNs();
            st.dev->setTargetFrameNs(clock.frameIndex == 300 ? targetNs : 0);
        }
        if (!st.dev->beginFrame()) {
            continue;
        }
        st.app.render(host.width(), host.height(), static_cast<f32>(clock.elapsed));
        if (clock.frameIndex == 60) { // debug: adb exec-out run-as <pkg> cat files/te_screenshot.ppm
            char path[512];
            std::snprintf(path, sizeof(path), "%s/te_screenshot.ppm", host.internalDataPath());
            st.app.saveScreenshotPpm(path);
        }
        st.dev->endFrame();
    }
    st.destroy();
    TE_LOG_INFO("sample", "android_main ket thuc sau %llu frame", static_cast<unsigned long long>(clock.frameIndex));
}
