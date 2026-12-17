#include "vulkan_device.h"

namespace te::rhi::vk {

const char* resultName(VkResult r) {
    switch (r) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_INCOMPLETE: return "VK_INCOMPLETE";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
    case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_TOO_MANY_OBJECTS: return "VK_ERROR_TOO_MANY_OBJECTS";
    case VK_ERROR_FORMAT_NOT_SUPPORTED: return "VK_ERROR_FORMAT_NOT_SUPPORTED";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    case VK_ERROR_VALIDATION_FAILED_EXT: return "VK_ERROR_VALIDATION_FAILED_EXT";
    case VK_ERROR_OUT_OF_POOL_MEMORY: return "VK_ERROR_OUT_OF_POOL_MEMORY";
    case VK_ERROR_FRAGMENTED_POOL: return "VK_ERROR_FRAGMENTED_POOL";
    default: return "VK_ERROR_?";
    }
}

VkFormat toVkFormat(Format f) {
    switch (f) {
    case Format::Undefined: return VK_FORMAT_UNDEFINED;
    case Format::R8_UNORM: return VK_FORMAT_R8_UNORM;
    case Format::RG8_UNORM: return VK_FORMAT_R8G8_UNORM;
    case Format::RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
    case Format::RGBA8_SRGB: return VK_FORMAT_R8G8B8A8_SRGB;
    case Format::BGRA8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
    case Format::BGRA8_SRGB: return VK_FORMAT_B8G8R8A8_SRGB;
    case Format::R16_FLOAT: return VK_FORMAT_R16_SFLOAT;
    case Format::RG16_FLOAT: return VK_FORMAT_R16G16_SFLOAT;
    case Format::RGBA16_FLOAT: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Format::R32_FLOAT: return VK_FORMAT_R32_SFLOAT;
    case Format::RG32_FLOAT: return VK_FORMAT_R32G32_SFLOAT;
    case Format::RGB32_FLOAT: return VK_FORMAT_R32G32B32_SFLOAT;
    case Format::RGBA32_FLOAT: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case Format::RG16_SNORM: return VK_FORMAT_R16G16_SNORM;
    case Format::RGBA16_SNORM: return VK_FORMAT_R16G16B16A16_SNORM;
    case Format::RGBA8_SNORM: return VK_FORMAT_R8G8B8A8_SNORM;
    case Format::RGBA8_UINT: return VK_FORMAT_R8G8B8A8_UINT;
    case Format::RG16_FLOAT_VERTEX: return VK_FORMAT_R16G16_SFLOAT;
    case Format::R11G11B10_FLOAT: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    case Format::RGB10A2_UNORM: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case Format::D16_UNORM: return VK_FORMAT_D16_UNORM;
    case Format::D24_UNORM_S8_UINT: return VK_FORMAT_D24_UNORM_S8_UINT;
    case Format::D32_FLOAT: return VK_FORMAT_D32_SFLOAT;
    case Format::D32_FLOAT_S8_UINT: return VK_FORMAT_D32_SFLOAT_S8_UINT;
    case Format::ETC2_RGB8_UNORM: return VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK;
    case Format::ETC2_RGB8_SRGB: return VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK;
    case Format::ETC2_RGBA8_UNORM: return VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK;
    case Format::ETC2_RGBA8_SRGB: return VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK;
    case Format::EAC_R11_UNORM: return VK_FORMAT_EAC_R11_UNORM_BLOCK;
    case Format::EAC_RG11_UNORM: return VK_FORMAT_EAC_R11G11_UNORM_BLOCK;
    case Format::ASTC_4x4_UNORM: return VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
    case Format::ASTC_4x4_SRGB: return VK_FORMAT_ASTC_4x4_SRGB_BLOCK;
    case Format::ASTC_6x6_UNORM: return VK_FORMAT_ASTC_6x6_UNORM_BLOCK;
    case Format::ASTC_6x6_SRGB: return VK_FORMAT_ASTC_6x6_SRGB_BLOCK;
    case Format::ASTC_8x8_UNORM: return VK_FORMAT_ASTC_8x8_UNORM_BLOCK;
    case Format::ASTC_8x8_SRGB: return VK_FORMAT_ASTC_8x8_SRGB_BLOCK;
    case Format::BC1_RGBA_UNORM: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case Format::BC3_RGBA_UNORM: return VK_FORMAT_BC3_UNORM_BLOCK;
    case Format::BC7_RGBA_UNORM: return VK_FORMAT_BC7_UNORM_BLOCK;
    case Format::Count: break;
    }
    return VK_FORMAT_UNDEFINED;
}

Format fromVkFormat(VkFormat f) {
    switch (f) {
    case VK_FORMAT_B8G8R8A8_UNORM: return Format::BGRA8_UNORM;
    case VK_FORMAT_B8G8R8A8_SRGB: return Format::BGRA8_SRGB;
    case VK_FORMAT_R8G8B8A8_UNORM: return Format::RGBA8_UNORM;
    case VK_FORMAT_R8G8B8A8_SRGB: return Format::RGBA8_SRGB;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return Format::RGB10A2_UNORM;
    case VK_FORMAT_R16G16B16A16_SFLOAT: return Format::RGBA16_FLOAT;
    default: return Format::Undefined;
    }
}

bool formatHasStencil(Format f) { return f == Format::D24_UNORM_S8_UINT || f == Format::D32_FLOAT_S8_UINT; }

// ---------------------------------------------------------------------------
// Enum mapping
// ---------------------------------------------------------------------------
VkAttachmentLoadOp toVk(LoadOp op) {
    switch (op) {
    case LoadOp::Load: return VK_ATTACHMENT_LOAD_OP_LOAD;
    case LoadOp::Clear: return VK_ATTACHMENT_LOAD_OP_CLEAR;
    case LoadOp::DontCare: return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    }
    return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
}
VkAttachmentStoreOp toVk(StoreOp op) {
    return op == StoreOp::Store ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
}
VkPrimitiveTopology toVk(PrimitiveTopology t) {
    switch (t) {
    case PrimitiveTopology::TriangleList: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    case PrimitiveTopology::TriangleStrip: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case PrimitiveTopology::LineList: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case PrimitiveTopology::PointList: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    }
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}
VkCullModeFlags toVk(CullMode c) {
    switch (c) {
    case CullMode::None: return VK_CULL_MODE_NONE;
    case CullMode::Front: return VK_CULL_MODE_FRONT_BIT;
    case CullMode::Back: return VK_CULL_MODE_BACK_BIT;
    }
    return VK_CULL_MODE_NONE;
}
VkCompareOp toVk(CompareOp c) {
    switch (c) {
    case CompareOp::Never: return VK_COMPARE_OP_NEVER;
    case CompareOp::Less: return VK_COMPARE_OP_LESS;
    case CompareOp::Equal: return VK_COMPARE_OP_EQUAL;
    case CompareOp::LessEqual: return VK_COMPARE_OP_LESS_OR_EQUAL;
    case CompareOp::Greater: return VK_COMPARE_OP_GREATER;
    case CompareOp::NotEqual: return VK_COMPARE_OP_NOT_EQUAL;
    case CompareOp::GreaterEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case CompareOp::Always: return VK_COMPARE_OP_ALWAYS;
    }
    return VK_COMPARE_OP_ALWAYS;
}
VkBlendFactor toVk(BlendFactor f) {
    switch (f) {
    case BlendFactor::Zero: return VK_BLEND_FACTOR_ZERO;
    case BlendFactor::One: return VK_BLEND_FACTOR_ONE;
    case BlendFactor::SrcAlpha: return VK_BLEND_FACTOR_SRC_ALPHA;
    case BlendFactor::OneMinusSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DstAlpha: return VK_BLEND_FACTOR_DST_ALPHA;
    case BlendFactor::OneMinusDstAlpha: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case BlendFactor::SrcColor: return VK_BLEND_FACTOR_SRC_COLOR;
    case BlendFactor::DstColor: return VK_BLEND_FACTOR_DST_COLOR;
    }
    return VK_BLEND_FACTOR_ONE;
}
VkBlendOp toVk(BlendOp o) {
    switch (o) {
    case BlendOp::Add: return VK_BLEND_OP_ADD;
    case BlendOp::Subtract: return VK_BLEND_OP_SUBTRACT;
    case BlendOp::ReverseSubtract: return VK_BLEND_OP_REVERSE_SUBTRACT;
    case BlendOp::Min: return VK_BLEND_OP_MIN;
    case BlendOp::Max: return VK_BLEND_OP_MAX;
    }
    return VK_BLEND_OP_ADD;
}
VkFilter toVk(Filter f) { return f == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR; }
VkSamplerMipmapMode toVkMip(Filter f) {
    return f == Filter::Nearest ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
}
VkSamplerAddressMode toVk(AddressMode m) {
    switch (m) {
    case AddressMode::Repeat: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case AddressMode::MirrorRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case AddressMode::ClampToEdge: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
}
VkShaderStageFlagBits toVk(ShaderStage s) {
    switch (s) {
    case ShaderStage::Vertex: return VK_SHADER_STAGE_VERTEX_BIT;
    case ShaderStage::Fragment: return VK_SHADER_STAGE_FRAGMENT_BIT;
    case ShaderStage::Compute: return VK_SHADER_STAGE_COMPUTE_BIT;
    }
    return VK_SHADER_STAGE_VERTEX_BIT;
}
VkShaderStageFlags stageMaskToVk(u8 mask) {
    if (mask == 0) {
        return VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkShaderStageFlags f = 0;
    if (mask & (1u << static_cast<u8>(ShaderStage::Vertex))) {
        f |= VK_SHADER_STAGE_VERTEX_BIT;
    }
    if (mask & (1u << static_cast<u8>(ShaderStage::Fragment))) {
        f |= VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    if (mask & (1u << static_cast<u8>(ShaderStage::Compute))) {
        f |= VK_SHADER_STAGE_COMPUTE_BIT;
    }
    return f;
}
VkDescriptorType toVk(BindingType t) {
    switch (t) {
    case BindingType::UniformBuffer: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case BindingType::UniformBufferDynamic: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    case BindingType::StorageBuffer: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    case BindingType::SampledTexture: return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    case BindingType::Sampler: return VK_DESCRIPTOR_TYPE_SAMPLER;
    case BindingType::InputAttachment: return VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
    }
    return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}
VkSampleCountFlagBits toVkSamples(u32 n) {
    switch (n) {
    case 2: return VK_SAMPLE_COUNT_2_BIT;
    case 4: return VK_SAMPLE_COUNT_4_BIT;
    case 8: return VK_SAMPLE_COUNT_8_BIT;
    default: return VK_SAMPLE_COUNT_1_BIT;
    }
}
VkBufferUsageFlags toVk(BufferUsage u) {
    VkBufferUsageFlags f = 0;
    if (has(u, BufferUsage::Vertex)) {
        f |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    }
    if (has(u, BufferUsage::Index)) {
        f |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    }
    if (has(u, BufferUsage::Uniform)) {
        f |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    }
    if (has(u, BufferUsage::Storage)) {
        f |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    }
    if (has(u, BufferUsage::Indirect)) {
        f |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    }
    if (has(u, BufferUsage::TransferSrc)) {
        f |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    }
    if (has(u, BufferUsage::TransferDst)) {
        f |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    }
    return f;
}
VkImageUsageFlags toVk(TextureUsage u, bool depth) {
    VkImageUsageFlags f = 0;
    if (has(u, TextureUsage::Sampled)) {
        f |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    if (has(u, TextureUsage::Storage)) {
        f |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    if (has(u, TextureUsage::RenderTarget)) {
        f |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    if (has(u, TextureUsage::DepthStencil) || (depth && has(u, TextureUsage::RenderTarget))) {
        f |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        f &= ~static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    }
    if (has(u, TextureUsage::TransferSrc)) {
        f |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if (has(u, TextureUsage::TransferDst)) {
        f |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }
    if (has(u, TextureUsage::InputAttachment)) {
        f |= VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    }
    if (has(u, TextureUsage::Transient)) {
        f |= VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
    }
    return f;
}


} // namespace te::rhi::vk
