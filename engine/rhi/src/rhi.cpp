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

bool isSrgbFormat(Format f) {
    switch (f) {
    case Format::RGBA8_SRGB:
    case Format::BGRA8_SRGB:
    case Format::ETC2_RGB8_SRGB:
    case Format::ETC2_RGBA8_SRGB:
    case Format::ASTC_4x4_SRGB:
    case Format::ASTC_6x6_SRGB:
    case Format::ASTC_8x8_SRGB: return true;
    default: return false;
    }
}

void formatBlockInfo(Format f, u32& bw, u32& bh, u32& bytes) {
    bw = bh = 1;
    switch (f) {
    case Format::Undefined: bytes = 0; return;
    case Format::R8_UNORM: bytes = 1; return;
    case Format::RG8_UNORM:
    case Format::R16_FLOAT:
    case Format::D16_UNORM: bytes = 2; return;
    case Format::RGBA8_UNORM:
    case Format::RGBA8_SRGB:
    case Format::BGRA8_UNORM:
    case Format::BGRA8_SRGB:
    case Format::RGBA8_SNORM:
    case Format::RGBA8_UINT:
    case Format::RG16_FLOAT:
    case Format::RG16_FLOAT_VERTEX:
    case Format::RG16_SNORM:
    case Format::R32_FLOAT:
    case Format::R11G11B10_FLOAT:
    case Format::RGB10A2_UNORM:
    case Format::D24_UNORM_S8_UINT:
    case Format::D32_FLOAT: bytes = 4; return;
    case Format::D32_FLOAT_S8_UINT: bytes = 5; return;
    case Format::RGBA16_FLOAT:
    case Format::RGBA16_SNORM:
    case Format::RG32_FLOAT: bytes = 8; return;
    case Format::RGB32_FLOAT: bytes = 12; return;
    case Format::RGBA32_FLOAT: bytes = 16; return;
    case Format::ETC2_RGB8_UNORM:
    case Format::ETC2_RGB8_SRGB:
    case Format::EAC_R11_UNORM:
    case Format::BC1_RGBA_UNORM: bw = bh = 4; bytes = 8; return;
    case Format::ETC2_RGBA8_UNORM:
    case Format::ETC2_RGBA8_SRGB:
    case Format::EAC_RG11_UNORM:
    case Format::ASTC_4x4_UNORM:
    case Format::ASTC_4x4_SRGB:
    case Format::BC3_RGBA_UNORM:
    case Format::BC7_RGBA_UNORM: bw = bh = 4; bytes = 16; return;
    case Format::ASTC_6x6_UNORM:
    case Format::ASTC_6x6_SRGB: bw = bh = 6; bytes = 16; return;
    case Format::ASTC_8x8_UNORM:
    case Format::ASTC_8x8_SRGB: bw = bh = 8; bytes = 16; return;
    case Format::Count: break;
    }
    bytes = 0;
}

u64 formatMipBytes(Format f, u32 width, u32 height) {
    u32 bw, bh, bytes;
    formatBlockInfo(f, bw, bh, bytes);
    const u64 bx = (width + bw - 1) / bw, by = (height + bh - 1) / bh;
    return bx * by * bytes;
}

bool deviceSupportsFormat(const DeviceCaps& caps, Format f) {
    if (!isCompressedFormat(f)) {
        return true;
    }
    if (f >= Format::ASTC_4x4_UNORM && f <= Format::ASTC_8x8_SRGB) {
        return caps.astc;
    }
    if (f >= Format::BC1_RGBA_UNORM && f <= Format::BC7_RGBA_UNORM) {
        return caps.bc;
    }
    return caps.etc2;
}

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
