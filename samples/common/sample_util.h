#pragma once
// Tien ich dung chung cho sample desktop: chon backend mac dinh, tao cua so + device, chon blob shader.
#include <te/core/core.h>
#include <te/rhi/rhi.h>
#if defined(TE_HAS_WINDOW)
#include <te/platform/window.h>
#endif

#include <cstdlib>
#include <cstring>

// Bo (SPIR-V, MSL, GLSL ES) tu header sinh boi te_add_spirv_shaders.
#define TE_SHADER_PAIR(name)                                                                                   \
    te::Span<const te::u8>(k_##name##_spv, k_##name##_spv_size),                                                \
        te::Span<const te::u8>(k_##name##_msl, k_##name##_msl_size),                                            \
        te::Span<const te::u8>(k_##name##_glsl, k_##name##_glsl_size)

namespace sample {

inline te::Span<const te::u8> shaderFor(te::rhi::Backend b, te::Span<const te::u8> spv, te::Span<const te::u8> msl,
                                        te::Span<const te::u8> glsl) {
    return b == te::rhi::Backend::Metal ? msl : b == te::rhi::Backend::Gles3 ? glsl : spv;
}

// Backend tu bien moi truong TE_BACKEND (vulkan|metal|gles3|null), mac dinh = defaultBackend().
inline te::rhi::Backend backendFromEnv() {
    using namespace te::rhi;
    if (const char* e = std::getenv("TE_BACKEND")) {
        if (std::strcmp(e, "vulkan") == 0) return Backend::Vulkan;
        if (std::strcmp(e, "metal") == 0) return Backend::Metal;
        if (std::strcmp(e, "gles3") == 0) return Backend::Gles3;
        if (std::strcmp(e, "null") == 0) return Backend::Null;
    }
    return defaultBackend();
}

#if defined(TE_HAS_WINDOW)
// Cua so SDL3 + device cho backend mac dinh cua build (Metal tren macOS, Vulkan noi khac).
struct DesktopHost {
    te::platform::Window window;
    te::rhi::Device* dev = nullptr;
    te::rhi::Backend backend = te::rhi::Backend::Null;

    bool init(const char* title, bool vsync, bool validation) {
        using namespace te;
        using namespace te::rhi;
        backend = backendFromEnv();
        if (!isBackendCompiled(backend)) {
            TE_LOG_ERROR("sample", "Backend %s khong co trong build nay", backendName(backend));
            return false;
        }
        platform::WindowDesc wd;
        wd.title = title;
        wd.vulkan = backend == Backend::Vulkan;
        wd.metal = backend == Backend::Metal;
        wd.gles = backend == Backend::Gles3;
        if (!window.create(wd)) {
            return false;
        }
        DeviceDesc dd;
        dd.backend = backend;
        dd.width = window.pixelWidth();
        dd.height = window.pixelHeight();
        dd.enableValidation = validation;
        dd.vsync = vsync;
        dd.pipelineCachePath = "te_pipeline_cache.bin"; // canh file chay
        if (backend == Backend::Metal) {
            dd.nativeWindow = window.metalLayer();
            if (!dd.nativeWindow) {
                return false;
            }
        } else if (backend == Backend::Gles3) {
            if (!window.createGlContext()) {
                return false;
            }
            dd.glGetProcAddress = &platform::Window::glGetProcAddress;
            dd.glSwapBuffers = &platform::Window::glSwapThunk;
            dd.glSetSwapInterval = &platform::Window::glSwapIntervalThunk;
            dd.glHostUser = &window;
        } else if (backend == Backend::Vulkan) {
            dd.createSurface = platform::Window::surfaceCreateThunk;
            dd.createSurfaceUser = &window;
            const Span<const char* const> exts = window.vulkanInstanceExtensions();
            dd.instanceExtensions = exts.data();
            dd.instanceExtensionCount = static_cast<u32>(exts.size());
        }
        dev = createDevice(dd);
        if (!dev) {
            TE_LOG_ERROR("sample", "Khong tao duoc device %s", backendName(backend));
            return false;
        }
        TE_LOG_INFO("sample", "%s | GPU: %s | %s", backendName(backend), dev->caps().gpuName, dev->caps().driverInfo);
        return true;
    }
    void shutdown() {
        if (dev) {
            te::rhi::destroyDevice(dev);
            dev = nullptr;
        }
        window.destroy();
    }
};
#endif // TE_HAS_WINDOW

} // namespace sample
