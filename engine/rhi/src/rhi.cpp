#include <te/core/log.h>
#include <te/rhi/rhi.h>

namespace te::rhi {

Device* createNullDevice(const DeviceDesc& desc);
#if defined(TE_RHI_VULKAN)
Device* createVulkanDevice(const DeviceDesc& desc);
#endif
#if defined(TE_RHI_METAL)
Device* createMetalDevice(const DeviceDesc& desc);
#endif
#if defined(TE_RHI_GLES3)
Device* createGles3Device(const DeviceDesc& desc);
#endif

const char* backendName(Backend b) {
    switch (b) {
    case Backend::Null: return "null";
    case Backend::Vulkan: return "vulkan";
    case Backend::Metal: return "metal";
    case Backend::Gles3: return "gles3";
    }
    return "?";
}

bool isDepthFormat(Format f) {
    return f == Format::D16_UNORM || f == Format::D24_UNORM_S8_UINT || f == Format::D32_FLOAT ||
           f == Format::D32_FLOAT_S8_UINT;
}

bool isCompressedFormat(Format f) { return f >= Format::ETC2_RGB8_UNORM && f <= Format::BC7_RGBA_UNORM; }

bool isBackendCompiled(Backend b) {
    switch (b) {
    case Backend::Null: return true;
#if defined(TE_RHI_VULKAN)
    case Backend::Vulkan: return true;
#endif
#if defined(TE_RHI_METAL)
    case Backend::Metal: return true;
#endif
#if defined(TE_RHI_GLES3)
    case Backend::Gles3: return true;
#endif
    default: return false;
    }
}

Backend defaultBackend() {
    if (isBackendCompiled(Backend::Metal)) {
        return Backend::Metal;
    }
    if (isBackendCompiled(Backend::Vulkan)) {
        return Backend::Vulkan;
    }
    if (isBackendCompiled(Backend::Gles3)) {
        return Backend::Gles3;
    }
    return Backend::Null;
}

Device* createDevice(const DeviceDesc& desc) {
    switch (desc.backend) {
    case Backend::Null: return createNullDevice(desc);
#if defined(TE_RHI_VULKAN)
    case Backend::Vulkan: return createVulkanDevice(desc);
#endif
#if defined(TE_RHI_METAL)
    case Backend::Metal: return createMetalDevice(desc);
#endif
#if defined(TE_RHI_GLES3)
    case Backend::Gles3: return createGles3Device(desc);
#endif
    default:
        TE_LOG_ERROR("rhi", "Backend '%s' chua duoc compile vao build nay", backendName(desc.backend));
        return nullptr;
    }
}

void destroyDevice(Device* device) {
    if (device) {
        device->waitIdle();
        delete device;
    }
}

} // namespace te::rhi
