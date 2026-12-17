// Sample 03 (host desktop): benchmark N draw qua 3 mode. Mac dinh vsync tat, chay lan luot moi mode
// --frames-per-mode frame roi in bang ket qua.
//   sample_03_rhi_stress [frames] [--objects N] [--mode dynamic|instanced|indirect|all]
//                        [--frames-per-mode N] [--vsync] [--screenshot out.ppm]
#include "stress_app.h"

#include <te/platform/platform.h>
#include <te/platform/window.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace te;
using namespace te::rhi;

namespace {

bool parseMode(const char* s, StressMode& out) {
    for (u32 i = 0; i < static_cast<u32>(StressMode::Count); ++i) {
        if (std::strcmp(s, stressModeName(static_cast<StressMode>(i))) == 0) {
            out = static_cast<StressMode>(i);
            return true;
        }
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    setLogLevel(LogLevel::Info);
    u64 maxFrames = 0;
    u32 objects = 10000;
    u32 framesPerMode = 300;
    bool vsync = false;
    bool allModes = true;
    StressMode single = StressMode::DynamicUbo;
    const char* screenshotPath = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--objects") == 0 && i + 1 < argc) {
            objects = static_cast<u32>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--frames-per-mode") == 0 && i + 1 < argc) {
            framesPerMode = static_cast<u32>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            ++i;
            if (std::strcmp(argv[i], "all") == 0) {
                allModes = true;
            } else if (parseMode(argv[i], single)) {
                allModes = false;
            } else {
                std::fprintf(stderr, "mode khong hop le: %s\n", argv[i]);
                return 2;
            }
        } else if (std::strcmp(argv[i], "--vsync") == 0) {
            vsync = true;
        } else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshotPath = argv[++i];
        } else {
            maxFrames = static_cast<u64>(std::strtoull(argv[i], nullptr, 10));
        }
    }

    platform::Window window;
    platform::WindowDesc wd;
    wd.title = "TEngine - 03_rhi_stress (Vulkan)";
    if (!window.create(wd)) {
        return 1;
    }

    DeviceDesc dd;
    dd.backend = Backend::Vulkan;
    dd.createSurface = platform::Window::surfaceCreateThunk;
    dd.createSurfaceUser = &window;
    const Span<const char* const> exts = window.vulkanInstanceExtensions();
    dd.instanceExtensions = exts.data();
    dd.instanceExtensionCount = static_cast<u32>(exts.size());
    dd.width = window.pixelWidth();
    dd.height = window.pixelHeight();
    dd.enableValidation = false; // benchmark: validation lam lech so do; bat tay khi debug
    dd.vsync = vsync;
    Device* dev = createDevice(dd);
    if (!dev) {
        TE_LOG_ERROR("sample", "Khong tao duoc Vulkan device");
        return 1;
    }
    const DeviceCaps& caps = dev->caps();
    TE_LOG_INFO("sample", "GPU: %s | %s", caps.gpuName, caps.driverInfo);

    StressApp app;
    if (!app.init(dev, objects)) {
        destroyDevice(dev);
        return 1;
    }

    // Danh sach mode se chay.
    StressMode modes[static_cast<u32>(StressMode::Count)];
    u32 modeCount = 0;
    if (allModes) {
        for (u32 i = 0; i < static_cast<u32>(StressMode::Count); ++i) {
            const StressMode m = static_cast<StressMode>(i);
            if (app.modeSupported(m)) {
                modes[modeCount++] = m;
            } else {
                TE_LOG_WARN("stress", "mode %s khong ho tro tren GPU nay, bo qua", stressModeName(m));
            }
        }
    } else {
        if (!app.modeSupported(single)) {
            TE_LOG_ERROR("stress", "mode %s khong ho tro tren GPU nay", stressModeName(single));
            app.shutdown();
            destroyDevice(dev);
            return 1;
        }
        modes[modeCount++] = single;
    }
    u32 modeIdx = 0;
    app.setMode(modes[0]);
    StressBench bench;
    bench.beginMode();

    FrameClock clock;
    clock.start();
    Stopwatch frameSw, titleSw;
    u32 framesSinceTitle = 0;
    bool finished = false;
    while (!finished && window.pollEvents()) {
        clock.tick();
        if (window.input().resized) {
            dev->resize(window.pixelWidth(), window.pixelHeight());
        }
        if (window.input().minimized || !dev->beginFrame()) {
            platform::sleepMs(10);
            continue;
        }
        app.render(window.pixelWidth(), window.pixelHeight(), static_cast<f32>(clock.elapsed));
        if (screenshotPath && clock.frameIndex == 60) {
            app.saveScreenshotPpm(screenshotPath);
        }
        dev->endFrame();
        bench.add(app.mode(), frameSw.elapsedMs(), app.lastStats());
        frameSw.reset();

        ++framesSinceTitle;
        if (titleSw.elapsedMs() > 500.0) {
            char title[200];
            std::snprintf(title, sizeof(title), "TEngine 03_rhi_stress | %s | %u obj | %.1f fps | record %.2f ms | %s",
                          stressModeName(app.mode()), app.objectCount(),
                          static_cast<double>(framesSinceTitle) / (titleSw.elapsedMs() / 1000.0),
                          app.lastStats().recordMs, caps.gpuName);
            window.setTitle(title);
            titleSw.reset();
            framesSinceTitle = 0;
        }
        if (bench.framesInMode >= framesPerMode) { // het luot cua mode nay
            bench.report(app.mode(), app.objectCount());
            if (++modeIdx >= modeCount) {
                if (allModes || maxFrames == 0) {
                    finished = true; // chay 1 luot du cac mode roi thoat (benchmark)
                } else {
                    modeIdx = 0;
                }
            }
            if (!finished) {
                app.setMode(modes[modeIdx]);
                bench.beginMode();
            }
        }
        if (maxFrames && clock.frameIndex >= maxFrames) {
            if (bench.framesInMode > 0) {
                bench.report(app.mode(), app.objectCount());
            }
            break;
        }
    }

    TE_LOG_INFO("stress", "---- tong ket %s | %u object | vsync %d ----", caps.gpuName, app.objectCount(), vsync ? 1 : 0);
    for (u32 i = 0; i < modeCount; ++i) {
        bench.report(modes[i], app.objectCount());
    }
    app.shutdown();
    destroyDevice(dev);
    TE_LOG_INFO("sample", "done: %llu frame", static_cast<unsigned long long>(clock.frameIndex));
    return 0;
}
