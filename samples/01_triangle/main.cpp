// Sample 01 (host desktop): SDL3 window + Vulkan device, noi dung trong TriangleApp.
// Kiem tra: swapchain, pipeline, vertex buffer, UBO (set 0 per-frame, set 3 per-draw dynamic), resize.
#include "triangle_app.h"

#include <te/platform/platform.h>
#include <te/platform/window.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace te;
using namespace te::rhi;

int main(int argc, char** argv) {
    setLogLevel(LogLevel::Info);
    u64 maxFrames = 0; // 0 = chay den khi dong cua so
    const char* screenshotPath = nullptr; // --screenshot <file.ppm>: chup frame 60 roi tiep tuc
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshotPath = argv[++i];
        } else {
            maxFrames = static_cast<u64>(std::strtoull(argv[i], nullptr, 10));
        }
    }

    platform::Window window;
    platform::WindowDesc wd;
    wd.title = "TEngine - 01_triangle (Vulkan)";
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
    dd.enableValidation = true; // tu tat neu khong co layer
    Device* dev = createDevice(dd);
    if (!dev) {
        TE_LOG_ERROR("sample", "Khong tao duoc Vulkan device");
        return 1;
    }
    const DeviceCaps& caps = dev->caps();
    TE_LOG_INFO("sample", "GPU: %s | %s", caps.gpuName, caps.driverInfo);

    TriangleApp app;
    if (!app.init(dev)) {
        destroyDevice(dev);
        return 1;
    }

    FrameClock clock;
    clock.start();
    Stopwatch titleSw;
    u32 framesSinceTitle = 0;
    while (window.pollEvents()) {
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

        ++framesSinceTitle;
        if (titleSw.elapsedMs() > 500.0) {
            char title[160];
            std::snprintf(title, sizeof(title), "TEngine 01_triangle | %.1f fps | %u draw | %s",
                          static_cast<double>(framesSinceTitle) / (titleSw.elapsedMs() / 1000.0),
                          dev->stats().drawCalls, caps.gpuName);
            window.setTitle(title);
            titleSw.reset();
            framesSinceTitle = 0;
        }
        if (maxFrames && clock.frameIndex >= maxFrames) {
            break;
        }
    }

    app.shutdown();
    destroyDevice(dev);
    TE_LOG_INFO("sample", "done: %llu frame", static_cast<unsigned long long>(clock.frameIndex));
    return 0;
}
