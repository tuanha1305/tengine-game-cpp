#include "metal_common.h"

namespace te::rhi::mtl {

NSString* nsString(const char* s) { return [NSString stringWithUTF8String:s ? s : ""]; }

bool formatHasStencil(Format f) { return f == Format::D24_UNORM_S8_UINT || f == Format::D32_FLOAT_S8_UINT; }

MTLPixelFormat toMtl(Format f, bool depth24Supported) {
    switch (f) {
    case Format::R8_UNORM: return MTLPixelFormatR8Unorm;
    case Format::RG8_UNORM: return MTLPixelFormatRG8Unorm;
    case Format::RGBA8_UNORM: return MTLPixelFormatRGBA8Unorm;
    case Format::RGBA8_SRGB: return MTLPixelFormatRGBA8Unorm_sRGB;
    case Format::BGRA8_UNORM: return MTLPixelFormatBGRA8Unorm;
    case Format::BGRA8_SRGB: return MTLPixelFormatBGRA8Unorm_sRGB;
    case Format::R16_FLOAT: return MTLPixelFormatR16Float;
    case Format::RG16_FLOAT: return MTLPixelFormatRG16Float;
    case Format::RGBA16_FLOAT: return MTLPixelFormatRGBA16Float;
    case Format::R32_FLOAT: return MTLPixelFormatR32Float;
    case Format::RG32_FLOAT: return MTLPixelFormatRG32Float;
    case Format::RGBA32_FLOAT: return MTLPixelFormatRGBA32Float;
    case Format::RGBA8_SNORM: return MTLPixelFormatRGBA8Snorm;
    case Format::RGBA8_UINT: return MTLPixelFormatRGBA8Uint;
    case Format::RG16_SNORM: return MTLPixelFormatRG16Snorm;
    case Format::RGBA16_SNORM: return MTLPixelFormatRGBA16Snorm;
    case Format::R11G11B10_FLOAT: return MTLPixelFormatRG11B10Float;
    case Format::RGB10A2_UNORM: return MTLPixelFormatRGB10A2Unorm;
    case Format::D16_UNORM: return MTLPixelFormatDepth16Unorm;
    case Format::D24_UNORM_S8_UINT:
#if TARGET_OS_OSX
        if (depth24Supported) {
            return MTLPixelFormatDepth24Unorm_Stencil8;
        }
#else
        TE_UNUSED(depth24Supported);
#endif
        return MTLPixelFormatDepth32Float_Stencil8;
    case Format::D32_FLOAT: return MTLPixelFormatDepth32Float;
    case Format::D32_FLOAT_S8_UINT: return MTLPixelFormatDepth32Float_Stencil8;
    case Format::ETC2_RGB8_UNORM: return MTLPixelFormatETC2_RGB8;
    case Format::ETC2_RGB8_SRGB: return MTLPixelFormatETC2_RGB8_sRGB;
    case Format::ETC2_RGBA8_UNORM: return MTLPixelFormatEAC_RGBA8;
    case Format::ETC2_RGBA8_SRGB: return MTLPixelFormatEAC_RGBA8_sRGB;
    case Format::EAC_R11_UNORM: return MTLPixelFormatEAC_R11Unorm;
    case Format::EAC_RG11_UNORM: return MTLPixelFormatEAC_RG11Unorm;
    case Format::ASTC_4x4_UNORM: return MTLPixelFormatASTC_4x4_LDR;
    case Format::ASTC_4x4_SRGB: return MTLPixelFormatASTC_4x4_sRGB;
    case Format::ASTC_6x6_UNORM: return MTLPixelFormatASTC_6x6_LDR;
    case Format::ASTC_6x6_SRGB: return MTLPixelFormatASTC_6x6_sRGB;
    case Format::ASTC_8x8_UNORM: return MTLPixelFormatASTC_8x8_LDR;
    case Format::ASTC_8x8_SRGB: return MTLPixelFormatASTC_8x8_sRGB;
#if TARGET_OS_OSX
    case Format::BC1_RGBA_UNORM: return MTLPixelFormatBC1_RGBA;
    case Format::BC3_RGBA_UNORM: return MTLPixelFormatBC3_RGBA;
    case Format::BC7_RGBA_UNORM: return MTLPixelFormatBC7_RGBAUnorm;
#endif
    default: return MTLPixelFormatInvalid;
    }
}

MTLVertexFormat toMtlVertex(Format f) {
    switch (f) {
    case Format::R8_UNORM: return MTLVertexFormatUCharNormalized;
    case Format::RG8_UNORM: return MTLVertexFormatUChar2Normalized;
    case Format::RGBA8_UNORM: return MTLVertexFormatUChar4Normalized;
    case Format::RGBA8_SNORM: return MTLVertexFormatChar4Normalized;
    case Format::RGBA8_UINT: return MTLVertexFormatUChar4;
    case Format::R16_FLOAT: return MTLVertexFormatHalf;
    case Format::RG16_FLOAT:
    case Format::RG16_FLOAT_VERTEX: return MTLVertexFormatHalf2;
    case Format::RGBA16_FLOAT: return MTLVertexFormatHalf4;
    case Format::RG16_SNORM: return MTLVertexFormatShort2Normalized;
    case Format::RGBA16_SNORM: return MTLVertexFormatShort4Normalized;
    case Format::R32_FLOAT: return MTLVertexFormatFloat;
    case Format::RG32_FLOAT: return MTLVertexFormatFloat2;
    case Format::RGB32_FLOAT: return MTLVertexFormatFloat3;
    case Format::RGBA32_FLOAT: return MTLVertexFormatFloat4;
    case Format::RGB10A2_UNORM: return MTLVertexFormatUInt1010102Normalized;
    default: return MTLVertexFormatInvalid;
    }
}

MTLLoadAction toMtl(LoadOp op) {
    switch (op) {
    case LoadOp::Load: return MTLLoadActionLoad;
    case LoadOp::Clear: return MTLLoadActionClear;
    default: return MTLLoadActionDontCare;
    }
}
MTLStoreAction toMtl(StoreOp op) { return op == StoreOp::Store ? MTLStoreActionStore : MTLStoreActionDontCare; }

MTLPrimitiveType toMtl(PrimitiveTopology t) {
    switch (t) {
    case PrimitiveTopology::TriangleStrip: return MTLPrimitiveTypeTriangleStrip;
    case PrimitiveTopology::LineList: return MTLPrimitiveTypeLine;
    case PrimitiveTopology::PointList: return MTLPrimitiveTypePoint;
    default: return MTLPrimitiveTypeTriangle;
    }
}
MTLCullMode toMtl(CullMode c) {
    switch (c) {
    case CullMode::Front: return MTLCullModeFront;
    case CullMode::Back: return MTLCullModeBack;
    default: return MTLCullModeNone;
    }
}
MTLWinding toMtl(FrontFace f) { return f == FrontFace::CW ? MTLWindingClockwise : MTLWindingCounterClockwise; }

MTLCompareFunction toMtl(CompareOp c) {
    switch (c) {
    case CompareOp::Never: return MTLCompareFunctionNever;
    case CompareOp::Less: return MTLCompareFunctionLess;
    case CompareOp::Equal: return MTLCompareFunctionEqual;
    case CompareOp::LessEqual: return MTLCompareFunctionLessEqual;
    case CompareOp::Greater: return MTLCompareFunctionGreater;
    case CompareOp::NotEqual: return MTLCompareFunctionNotEqual;
    case CompareOp::GreaterEqual: return MTLCompareFunctionGreaterEqual;
    default: return MTLCompareFunctionAlways;
    }
}
MTLBlendFactor toMtl(BlendFactor f) {
    switch (f) {
    case BlendFactor::Zero: return MTLBlendFactorZero;
    case BlendFactor::One: return MTLBlendFactorOne;
    case BlendFactor::SrcAlpha: return MTLBlendFactorSourceAlpha;
    case BlendFactor::OneMinusSrcAlpha: return MTLBlendFactorOneMinusSourceAlpha;
    case BlendFactor::DstAlpha: return MTLBlendFactorDestinationAlpha;
    case BlendFactor::OneMinusDstAlpha: return MTLBlendFactorOneMinusDestinationAlpha;
    case BlendFactor::SrcColor: return MTLBlendFactorSourceColor;
    case BlendFactor::DstColor: return MTLBlendFactorDestinationColor;
    }
    return MTLBlendFactorOne;
}
MTLBlendOperation toMtl(BlendOp o) {
    switch (o) {
    case BlendOp::Subtract: return MTLBlendOperationSubtract;
    case BlendOp::ReverseSubtract: return MTLBlendOperationReverseSubtract;
    case BlendOp::Min: return MTLBlendOperationMin;
    case BlendOp::Max: return MTLBlendOperationMax;
    default: return MTLBlendOperationAdd;
    }
}
MTLSamplerMinMagFilter toMtl(Filter f) {
    return f == Filter::Nearest ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
}
MTLSamplerMipFilter toMtlMip(Filter f) {
    return f == Filter::Nearest ? MTLSamplerMipFilterNearest : MTLSamplerMipFilterLinear;
}
MTLSamplerAddressMode toMtl(AddressMode m) {
    switch (m) {
    case AddressMode::MirrorRepeat: return MTLSamplerAddressModeMirrorRepeat;
    case AddressMode::ClampToEdge: return MTLSamplerAddressModeClampToEdge;
    default: return MTLSamplerAddressModeRepeat;
    }
}
// RHI: bit0 R, bit1 G, bit2 B, bit3 A. Metal: Red = 1<<3 ... Alpha = 1.
MTLColorWriteMask toMtlWriteMask(u8 mask) {
    MTLColorWriteMask m = MTLColorWriteMaskNone;
    if (mask & 1) {
        m |= MTLColorWriteMaskRed;
    }
    if (mask & 2) {
        m |= MTLColorWriteMaskGreen;
    }
    if (mask & 4) {
        m |= MTLColorWriteMaskBlue;
    }
    if (mask & 8) {
        m |= MTLColorWriteMaskAlpha;
    }
    return m;
}

void formatBlockInfo(Format f, u32& bw, u32& bh, u32& bytes) {
    bw = bh = 1;
    switch (f) {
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
    default: bytes = 4; return;
    }
}

u64 estimateTextureBytes(const TextureDesc& d) {
    u32 bw, bh, bytes;
    formatBlockInfo(d.format, bw, bh, bytes);
    u64 total = 0;
    u32 w = d.width, h = d.height, z = d.depth;
    for (u32 m = 0; m < d.mipLevels; ++m) {
        total += static_cast<u64>((w + bw - 1) / bw) * ((h + bh - 1) / bh) * z * bytes;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        z = z > 1 ? z / 2 : 1;
    }
    return total * d.arrayLayers * d.sampleCount;
}

} // namespace te::rhi::mtl
