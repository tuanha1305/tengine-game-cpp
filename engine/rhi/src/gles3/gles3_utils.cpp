#include "gles3_common.h"

namespace te::rhi::gl {

const char* loadFuncs(Funcs& f, GetProcFn getProc) {
    const char* missing = nullptr;
    auto load = [&](const char* name) -> void* {
        void* p = getProc(name);
        if (!p && !missing) {
            missing = name;
        }
        return p;
    };
    // void* -> con tro ham: memcpy de tranh warning cast (conditionally-supported).
#define TE_GL_LOAD(type, name)                                                                                      \
    {                                                                                                               \
        void* p = load(#name);                                                                                      \
        std::memcpy(&f.name, &p, sizeof(p));                                                                        \
    }
    TE_GL_FUNCS(TE_GL_LOAD)
#undef TE_GL_LOAD
    auto loadOpt = [&](auto& dst, const char* a, const char* b) {
        void* p = getProc(a);
        if (!p) {
            p = getProc(b);
        }
        std::memcpy(&dst, &p, sizeof(p));
    };
    loadOpt(f.debugMessageCallback, "glDebugMessageCallbackKHR", "glDebugMessageCallback");
    loadOpt(f.pushDebugGroup, "glPushDebugGroupKHR", "glPushDebugGroup");
    loadOpt(f.popDebugGroup, "glPopDebugGroupKHR", "glPopDebugGroup");
    return missing;
}

GlFormat toGlFormat(Format f) {
    GlFormat g;
    auto plain = [&](GLenum i, GLenum fmt, GLenum t, u32 bytes) {
        g.internalFormat = i;
        g.format = fmt;
        g.type = t;
        g.blockBytes = bytes;
    };
    auto comp = [&](GLenum i, u32 bw, u32 bh, u32 bytes) {
        g.internalFormat = i;
        g.compressed = true;
        g.blockW = bw;
        g.blockH = bh;
        g.blockBytes = bytes;
    };
    switch (f) {
    case Format::R8_UNORM: plain(GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1); break;
    case Format::RG8_UNORM: plain(GL_RG8, GL_RG, GL_UNSIGNED_BYTE, 2); break;
    case Format::RGBA8_UNORM: plain(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4); break;
    case Format::RGBA8_SRGB: plain(GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4); break;
    case Format::BGRA8_UNORM: plain(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4); break; // GLES khong co BGRA8 core
    case Format::BGRA8_SRGB: plain(GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4); break;
    case Format::R16_FLOAT: plain(GL_R16F, GL_RED, GL_HALF_FLOAT, 2); break;
    case Format::RG16_FLOAT: plain(GL_RG16F, GL_RG, GL_HALF_FLOAT, 4); break;
    case Format::RGBA16_FLOAT: plain(GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, 8); break;
    case Format::R32_FLOAT: plain(GL_R32F, GL_RED, GL_FLOAT, 4); break;
    case Format::RG32_FLOAT: plain(GL_RG32F, GL_RG, GL_FLOAT, 8); break;
    case Format::RGB32_FLOAT: plain(GL_RGB32F, GL_RGB, GL_FLOAT, 12); break;
    case Format::RGBA32_FLOAT: plain(GL_RGBA32F, GL_RGBA, GL_FLOAT, 16); break;
    case Format::RGBA8_UINT: plain(GL_RGBA8UI, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, 4); break;
    case Format::R11G11B10_FLOAT: plain(GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV, 4); break;
    case Format::RGB10A2_UNORM: plain(GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, 4); break;
    case Format::D16_UNORM: plain(GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, 2); break;
    case Format::D24_UNORM_S8_UINT: plain(GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, 4); break;
    case Format::D32_FLOAT: plain(GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, 4); break;
    case Format::D32_FLOAT_S8_UINT:
        plain(GL_DEPTH32F_STENCIL8, GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV, 8);
        break;
    case Format::ETC2_RGB8_UNORM: comp(GL_COMPRESSED_RGB8_ETC2, 4, 4, 8); break;
    case Format::ETC2_RGB8_SRGB: comp(GL_COMPRESSED_SRGB8_ETC2, 4, 4, 8); break;
    case Format::ETC2_RGBA8_UNORM: comp(GL_COMPRESSED_RGBA8_ETC2_EAC, 4, 4, 16); break;
    case Format::ETC2_RGBA8_SRGB: comp(GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC, 4, 4, 16); break;
    case Format::EAC_R11_UNORM: comp(GL_COMPRESSED_R11_EAC, 4, 4, 8); break;
    case Format::EAC_RG11_UNORM: comp(GL_COMPRESSED_RG11_EAC, 4, 4, 16); break;
    case Format::ASTC_4x4_UNORM: comp(kCompressedRgbaAstc4x4, 4, 4, 16); break;
    case Format::ASTC_4x4_SRGB: comp(kCompressedSrgb8Alpha8Astc4x4, 4, 4, 16); break;
    case Format::ASTC_6x6_UNORM: comp(kCompressedRgbaAstc6x6, 6, 6, 16); break;
    case Format::ASTC_6x6_SRGB: comp(kCompressedSrgb8Alpha8Astc6x6, 6, 6, 16); break;
    case Format::ASTC_8x8_UNORM: comp(kCompressedRgbaAstc8x8, 8, 8, 16); break;
    case Format::ASTC_8x8_SRGB: comp(kCompressedSrgb8Alpha8Astc8x8, 8, 8, 16); break;
    case Format::BC1_RGBA_UNORM: comp(kCompressedRgbaS3tcDxt1, 4, 4, 8); break;
    case Format::BC3_RGBA_UNORM: comp(kCompressedRgbaS3tcDxt5, 4, 4, 16); break;
    case Format::BC7_RGBA_UNORM: comp(kCompressedRgbaBptcUnorm, 4, 4, 16); break;
    default: break; // vertex-only format (RG16_SNORM...) khong dung lam texture
    }
    return g;
}

u64 textureBytes(const TextureDesc& d) {
    const GlFormat g = toGlFormat(d.format);
    u64 total = 0;
    u32 w = d.width, h = d.height, z = d.depth;
    for (u32 m = 0; m < d.mipLevels; ++m) {
        const u64 bw = (w + g.blockW - 1) / g.blockW, bh = (h + g.blockH - 1) / g.blockH;
        total += bw * bh * z * g.blockBytes;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        z = z > 1 ? z / 2 : 1;
    }
    return total * d.arrayLayers * d.sampleCount;
}

const char* errorName(GLenum e) {
    switch (e) {
    case GL_INVALID_ENUM: return "GL_INVALID_ENUM";
    case GL_INVALID_VALUE: return "GL_INVALID_VALUE";
    case GL_INVALID_OPERATION: return "GL_INVALID_OPERATION";
    case GL_INVALID_FRAMEBUFFER_OPERATION: return "GL_INVALID_FRAMEBUFFER_OPERATION";
    case GL_OUT_OF_MEMORY: return "GL_OUT_OF_MEMORY";
    default: return "GL_?";
    }
}

void checkErrors(const Funcs& gl, const char* where) {
    for (GLenum e = gl.glGetError(); e != GL_NO_ERROR; e = gl.glGetError()) {
        TE_LOG_ERROR("gles", "%s: %s (0x%x)", where, errorName(e), static_cast<unsigned>(e));
    }
}

} // namespace te::rhi::gl
