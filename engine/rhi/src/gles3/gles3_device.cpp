#include "gles3_common.h"

#include <cstdio>

#if defined(TE_PLATFORM_ANDROID)
#include <EGL/egl.h>
#include <dlfcn.h>
#endif

namespace te::rhi {
namespace gl {

namespace {

GLenum compareFunc(CompareOp op) {
    switch (op) {
    case CompareOp::Never: return GL_NEVER;
    case CompareOp::Less: return GL_LESS;
    case CompareOp::Equal: return GL_EQUAL;
    case CompareOp::LessEqual: return GL_LEQUAL;
    case CompareOp::Greater: return GL_GREATER;
    case CompareOp::NotEqual: return GL_NOTEQUAL;
    case CompareOp::GreaterEqual: return GL_GEQUAL;
    default: return GL_ALWAYS;
    }
}
GLenum blendFactor(BlendFactor f) {
    switch (f) {
    case BlendFactor::Zero: return GL_ZERO;
    case BlendFactor::One: return GL_ONE;
    case BlendFactor::SrcAlpha: return GL_SRC_ALPHA;
    case BlendFactor::OneMinusSrcAlpha: return GL_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DstAlpha: return GL_DST_ALPHA;
    case BlendFactor::OneMinusDstAlpha: return GL_ONE_MINUS_DST_ALPHA;
    case BlendFactor::SrcColor: return GL_SRC_COLOR;
    case BlendFactor::DstColor: return GL_DST_COLOR;
    }
    return GL_ONE;
}
GLenum blendOp(BlendOp op) {
    switch (op) {
    case BlendOp::Add: return GL_FUNC_ADD;
    case BlendOp::Subtract: return GL_FUNC_SUBTRACT;
    case BlendOp::ReverseSubtract: return GL_FUNC_REVERSE_SUBTRACT;
    case BlendOp::Min: return GL_MIN;
    case BlendOp::Max: return GL_MAX;
    }
    return GL_FUNC_ADD;
}
GLenum topologyOf(PrimitiveTopology t) {
    switch (t) {
    case PrimitiveTopology::TriangleList: return GL_TRIANGLES;
    case PrimitiveTopology::TriangleStrip: return GL_TRIANGLE_STRIP;
    case PrimitiveTopology::LineList: return GL_LINES;
    case PrimitiveTopology::PointList: return GL_POINTS;
    }
    return GL_TRIANGLES;
}
GLenum wrapOf(AddressMode m) {
    switch (m) {
    case AddressMode::Repeat: return GL_REPEAT;
    case AddressMode::MirrorRepeat: return GL_MIRRORED_REPEAT;
    case AddressMode::ClampToEdge: return GL_CLAMP_TO_EDGE;
    }
    return GL_REPEAT;
}
bool isSamplerType(GLenum t) {
    switch (t) {
    case GL_SAMPLER_2D: case GL_SAMPLER_3D: case GL_SAMPLER_CUBE: case GL_SAMPLER_2D_SHADOW:
    case GL_SAMPLER_2D_ARRAY: case GL_SAMPLER_2D_ARRAY_SHADOW: case GL_SAMPLER_CUBE_SHADOW:
    case GL_INT_SAMPLER_2D: case GL_INT_SAMPLER_3D: case GL_INT_SAMPLER_CUBE: case GL_INT_SAMPLER_2D_ARRAY:
    case GL_UNSIGNED_INT_SAMPLER_2D: case GL_UNSIGNED_INT_SAMPLER_3D: case GL_UNSIGNED_INT_SAMPLER_CUBE:
    case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY:
        return true;
    default: return false;
    }
}

void GL_APIENTRY debugCallback(GLenum, GLenum type, GLuint id, GLenum severity, GLsizei, const GLchar* message,
                               const void*) {
    if (severity == kDebugSeverityNotification) {
        return;
    }
    if (type == 0x824C /*GL_DEBUG_TYPE_ERROR*/ || severity == 0x9146 /*HIGH*/) {
        TE_LOG_ERROR("gles", "[debug %u] %s", id, message);
    } else {
        TE_LOG_WARN("gles", "[debug %u] %s", id, message);
    }
}

#if defined(TE_PLATFORM_ANDROID)
void* g_glesLib = nullptr;
void* androidGetProc(const char* name) {
    void* p = nullptr;
    __eglMustCastToProperFunctionPointerType fn = eglGetProcAddress(name);
    std::memcpy(&p, &fn, sizeof(p));
    if (!p && g_glesLib) {
        p = dlsym(g_glesLib, name);
    }
    return p;
}
#endif

} // namespace

Gles3Device::Gles3Device()
    : m_buffers(systemAllocator(), MemTag::Rhi), m_textures(systemAllocator(), MemTag::Rhi),
      m_samplers(systemAllocator(), MemTag::Rhi), m_shaders(systemAllocator(), MemTag::Rhi),
      m_pipelines(systemAllocator(), MemTag::Rhi), m_layouts(systemAllocator(), MemTag::Rhi),
      m_groups(systemAllocator(), MemTag::Rhi), m_programs(systemAllocator(), MemTag::Rhi),
      m_fbos(systemAllocator(), MemTag::Rhi), m_cmd(*this) {}

Gles3Device::~Gles3Device() {
    if (!gl.glFinish) {
        return;
    }
    gl.glFinish();
    for (FboEntry& e : m_fbos) {
        gl.glDeleteFramebuffers(1, &e.fbo);
    }
    if (m_readFbo) {
        gl.glDeleteFramebuffers(1, &m_readFbo);
    }
    if (m_vao) {
        gl.glDeleteVertexArrays(1, &m_vao);
    }
    m_buffers.forEach([&](BufferHandle, BufferRes& b) {
        gl.glDeleteBuffers(1, &b.id);
        if (b.shadow) {
            systemAllocator().free(b.shadow, b.desc.size, MemTag::Rhi);
        }
    });
    m_textures.forEach([&](TextureHandle, TextureRes& t) {
        if (t.renderbuffer) {
            gl.glDeleteRenderbuffers(1, &t.id);
        } else if (!t.swapchain) {
            gl.glDeleteTextures(1, &t.id);
        }
    });
    m_samplers.forEach([&](SamplerHandle, SamplerRes& s) { gl.glDeleteSamplers(1, &s.id); });
    m_shaders.forEach([&](ShaderHandle, ShaderRes& s) { gl.glDeleteShader(s.id); });
    for (ProgramRes& p : m_programs) {
        if (p.id) {
            gl.glDeleteProgram(p.id);
        }
    }
    destroyContext();
}

// ---------------------------------------------------------------------------
// Context
// ---------------------------------------------------------------------------
bool Gles3Device::createContext(const DeviceDesc& desc) {
    GetProcFn getProc = nullptr;
    if (desc.glGetProcAddress) {
        // Host (SDL desktop) da tao context ES 3.0 va make current.
        getProc = desc.glGetProcAddress;
        m_hostSwap = desc.glSwapBuffers;
        m_hostUser = desc.glHostUser;
        m_headless = m_hostSwap == nullptr;
        if (desc.glSetSwapInterval) {
            desc.glSetSwapInterval(m_hostUser, m_vsync ? 1 : 0);
        }
    } else {
#if defined(TE_PLATFORM_ANDROID)
        EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, nullptr, nullptr)) {
            TE_LOG_ERROR("gles", "eglInitialize that bai (0x%x)", static_cast<unsigned>(eglGetError()));
            return false;
        }
        m_headless = desc.nativeWindow == nullptr;
        const EGLint attribs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE,
                                  m_headless ? EGL_PBUFFER_BIT : EGL_WINDOW_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                  EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 0,
                                  EGL_NONE};
        EGLConfig cfg = nullptr;
        EGLint n = 0;
        if (!eglChooseConfig(dpy, attribs, &cfg, 1, &n) || n == 0) {
            TE_LOG_ERROR("gles", "eglChooseConfig: khong co config ES3 RGBA8 D24");
            return false;
        }
        EGLSurface surf = EGL_NO_SURFACE;
        if (m_headless) {
            const EGLint pb[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
            surf = eglCreatePbufferSurface(dpy, cfg, pb);
        } else {
            surf = eglCreateWindowSurface(dpy, cfg, static_cast<EGLNativeWindowType>(desc.nativeWindow), nullptr);
        }
        if (surf == EGL_NO_SURFACE) {
            TE_LOG_ERROR("gles", "eglCreate*Surface that bai (0x%x)", static_cast<unsigned>(eglGetError()));
            return false;
        }
        const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttribs);
        if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, surf, surf, ctx)) {
            TE_LOG_ERROR("gles", "eglCreateContext/MakeCurrent that bai (0x%x)", static_cast<unsigned>(eglGetError()));
            return false;
        }
        eglSwapInterval(dpy, m_vsync ? 1 : 0);
        m_egl[0] = dpy;
        m_egl[1] = surf;
        m_egl[2] = ctx;
        if (!g_glesLib) {
            g_glesLib = dlopen("libGLESv3.so", RTLD_NOW | RTLD_LOCAL);
        }
        m_eglLib = g_glesLib;
        getProc = &androidGetProc;
#else
        TE_LOG_ERROR("gles", "GLES3 tren desktop can host cung cap context (DeviceDesc::glGetProcAddress)");
        return false;
#endif
    }
    if (const char* missing = loadFuncs(gl, getProc)) {
        TE_LOG_ERROR("gles", "Thieu ham GL '%s' (context khong phai ES 3.0?)", missing);
        return false;
    }
    return true;
}

void Gles3Device::destroyContext() {
#if defined(TE_PLATFORM_ANDROID)
    if (m_egl[0]) {
        EGLDisplay dpy = static_cast<EGLDisplay>(m_egl[0]);
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (m_egl[2]) {
            eglDestroyContext(dpy, static_cast<EGLContext>(m_egl[2]));
        }
        if (m_egl[1]) {
            eglDestroySurface(dpy, static_cast<EGLSurface>(m_egl[1]));
        }
        eglTerminate(dpy);
        m_egl[0] = m_egl[1] = m_egl[2] = nullptr;
    }
#endif
}

void Gles3Device::swapBuffers() {
    if (m_hostSwap) {
        m_hostSwap(m_hostUser);
        return;
    }
#if defined(TE_PLATFORM_ANDROID)
    if (m_egl[0] && m_egl[1]) {
        eglSwapBuffers(static_cast<EGLDisplay>(m_egl[0]), static_cast<EGLSurface>(m_egl[1]));
    }
#endif
}

void Gles3Device::querySurfaceSize() {
#if defined(TE_PLATFORM_ANDROID)
    if (m_egl[0] && m_egl[1] && !m_headless) {
        EGLint w = 0, h = 0;
        eglQuerySurface(static_cast<EGLDisplay>(m_egl[0]), static_cast<EGLSurface>(m_egl[1]), EGL_WIDTH, &w);
        eglQuerySurface(static_cast<EGLDisplay>(m_egl[0]), static_cast<EGLSurface>(m_egl[1]), EGL_HEIGHT, &h);
        if (w > 0 && h > 0) {
            m_width = static_cast<u32>(w);
            m_height = static_cast<u32>(h);
        }
    }
#endif
}

bool Gles3Device::init(const DeviceDesc& desc) {
    m_width = desc.width;
    m_height = desc.height;
    m_vsync = desc.vsync;
    if (!createContext(desc)) {
        return false;
    }
    querySurfaceSize();

    const char* renderer = reinterpret_cast<const char*>(gl.glGetString(GL_RENDERER));
    const char* version = reinterpret_cast<const char*>(gl.glGetString(GL_VERSION));
    std::snprintf(m_caps.gpuName, sizeof(m_caps.gpuName), "%s", renderer ? renderer : "?");
    std::snprintf(m_caps.driverInfo, sizeof(m_caps.driverInfo), "%s", version ? version : "?");
    m_caps.backend = Backend::Gles3;
    m_caps.compute = false;
    m_caps.subpassInput = false;
    m_caps.memorylessAttachment = false;
    m_caps.indirectDraw = false;
    m_caps.indirectFirstInstance = false;
    m_caps.etc2 = true; // core ES 3.0
    m_caps.swapchainFormat = Format::RGBA8_UNORM;
    GLint v = 0;
    gl.glGetIntegerv(GL_MAX_TEXTURE_SIZE, &v);
    m_caps.maxTextureSize = static_cast<u32>(v > 0 ? v : 2048);
    v = 0;
    gl.glGetIntegerv(GL_MAX_SAMPLES, &v); // ES 3.0: >= 4
    m_caps.maxSampleCount = v >= 8 ? 8u : v >= 4 ? 4u : v >= 2 ? 2u : 1u;
    gl.glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &v);
    m_caps.maxUniformBufferRange = static_cast<u32>(v > 0 ? v : 16384);
    gl.glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &v);
    m_caps.uniformBufferAlignment = static_cast<u32>(v > 0 ? v : 256);
    GLint extCount = 0;
    gl.glGetIntegerv(GL_NUM_EXTENSIONS, &extCount);
    bool debug = false;
    for (GLint i = 0; i < extCount; ++i) {
        const char* e = reinterpret_cast<const char*>(gl.glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (!e) {
            continue;
        }
        if (std::strcmp(e, "GL_KHR_texture_compression_astc_ldr") == 0) {
            m_caps.astc = true;
        } else if (std::strcmp(e, "GL_EXT_texture_compression_s3tc") == 0) {
            m_caps.bc = true;
        } else if (std::strcmp(e, "GL_EXT_texture_filter_anisotropic") == 0) {
            m_anisotropy = true;
            gl.glGetFloatv(kMaxTextureMaxAnisotropy, &m_maxAnisotropy);
        } else if (std::strcmp(e, "GL_KHR_debug") == 0) {
            debug = true;
        }
    }
    if (desc.enableValidation && debug && gl.debugMessageCallback) {
        gl.glEnable(kDebugOutput);
        gl.glEnable(kDebugOutputSynchronous);
        gl.debugMessageCallback(&debugCallback, nullptr);
    } else if (!debug) {
        gl.pushDebugGroup = nullptr;
        gl.popDebugGroup = nullptr;
    }

    gl.glGenVertexArrays(1, &m_vao);
    gl.glBindVertexArray(m_vao);
    gl.glGenFramebuffers(1, &m_readFbo);
    gl.glEnable(GL_SCISSOR_TEST);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.glPixelStorei(GL_PACK_ALIGNMENT, 1);

    TextureRes sw;
    sw.swapchain = true;
    sw.desc.format = m_caps.swapchainFormat;
    sw.desc.width = m_width ? m_width : 1;
    sw.desc.height = m_height ? m_height : 1;
    sw.desc.usage = TextureUsage::RenderTarget | TextureUsage::TransferSrc;
    sw.desc.debugName = "swapchain";
    m_swapchain = m_textures.insert(sw);

    TE_LOG_INFO("gles", "GLES3 san sang: %s | %s | %ux%u%s | astc=%d bc=%d aniso=%.0f debug=%d uboAlign=%u",
                m_caps.gpuName, m_caps.driverInfo, m_width, m_height, m_headless ? " (headless)" : "",
                m_caps.astc ? 1 : 0, m_caps.bc ? 1 : 0, static_cast<f64>(m_maxAnisotropy), debug ? 1 : 0,
                m_caps.uniformBufferAlignment);
    checkErrors(gl, "init");
    return true;
}

// ---------------------------------------------------------------------------
// Buffers
// ---------------------------------------------------------------------------
BufferHandle Gles3Device::createBuffer(const BufferDesc& desc, Span<const u8> init) {
    TE_ASSERT(desc.size > 0);
    BufferRes b;
    b.desc = desc;
    gl.glGenBuffers(1, &b.id);
    gl.glBindBuffer(GL_COPY_WRITE_BUFFER, b.id);
    const GLenum hint = desc.memory == MemoryUsage::CpuToGpu   ? GL_DYNAMIC_DRAW
                        : desc.memory == MemoryUsage::GpuToCpu ? GL_DYNAMIC_READ
                                                               : GL_STATIC_DRAW;
    TE_ASSERT(init.empty() || init.size() <= desc.size);
    gl.glBufferData(GL_COPY_WRITE_BUFFER, static_cast<GLsizeiptr>(desc.size), nullptr, hint);
    if (!init.empty()) {
        gl.glBufferSubData(GL_COPY_WRITE_BUFFER, 0, static_cast<GLsizeiptr>(init.size()), init.data());
    }
    if (desc.memory != MemoryUsage::GpuOnly) {
        b.shadow = static_cast<u8*>(systemAllocator().alloc(desc.size, 16, MemTag::Rhi));
        std::memset(b.shadow, 0, desc.size);
        if (!init.empty()) {
            std::memcpy(b.shadow, init.data(), init.size());
        }
    }
    ++m_stats.buffers;
    m_stats.bufferBytes += desc.size;
    return m_buffers.insert(b);
}

void Gles3Device::destroyBuffer(BufferHandle h) {
    if (BufferRes* b = m_buffers.get(h)) {
        gl.glDeleteBuffers(1, &b->id);
        if (b->shadow) {
            systemAllocator().free(b->shadow, b->desc.size, MemTag::Rhi);
        }
        m_stats.bufferBytes -= b->desc.size;
        --m_stats.buffers;
        m_buffers.erase(h);
    }
}

void* Gles3Device::mapBuffer(BufferHandle h) {
    BufferRes* b = m_buffers.get(h);
    TE_ASSERT(b && b->shadow, "mapBuffer: buffer GpuOnly");
    if (!b || !b->shadow) {
        return nullptr;
    }
    if (b->desc.memory == MemoryUsage::GpuToCpu) {
        gl.glBindBuffer(GL_COPY_READ_BUFFER, b->id);
        if (void* p = gl.glMapBufferRange(GL_COPY_READ_BUFFER, 0, static_cast<GLsizeiptr>(b->desc.size), GL_MAP_READ_BIT)) {
            std::memcpy(b->shadow, p, b->desc.size);
            gl.glUnmapBuffer(GL_COPY_READ_BUFFER);
        }
    }
    b->mapped = true;
    return b->shadow;
}

void Gles3Device::unmapBuffer(BufferHandle h) {
    BufferRes* b = m_buffers.get(h);
    if (!b || !b->mapped) {
        return;
    }
    b->mapped = false;
    if (b->desc.memory == MemoryUsage::CpuToGpu) {
        // Phase 0: upload ca buffer. Phase 1: theo doi vung ban (map range) + ring buffer orphaning.
        gl.glBindBuffer(GL_COPY_WRITE_BUFFER, b->id);
        gl.glBufferSubData(GL_COPY_WRITE_BUFFER, 0, static_cast<GLsizeiptr>(b->desc.size), b->shadow);
    }
}

// ---------------------------------------------------------------------------
// Textures & samplers
// ---------------------------------------------------------------------------
TextureHandle Gles3Device::createTexture(const TextureDesc& desc) {
    TE_ASSERT(desc.width > 0 && desc.height > 0 && desc.mipLevels > 0);
    TextureRes t;
    t.desc = desc;
    const GlFormat g = toGlFormat(desc.format);
    TE_ASSERT(g.internalFormat != 0, "format texture khong ho tro tren GLES3");
    t.internalFormat = g.internalFormat;
    t.bytes = textureBytes(desc);
    const bool depth = isDepthFormat(desc.format);
    const bool msaa = desc.sampleCount > 1;
    if (msaa) {
        // ES 3.0 khong co texture multisample: MSAA chi la renderbuffer, resolve bang glBlitFramebuffer o endRenderPass.
        TE_ASSERT(!has(desc.usage, TextureUsage::Sampled) && desc.type == TextureType::Tex2D && desc.mipLevels == 1 &&
                      desc.arrayLayers == 1,
                  "GLES3: texture MSAA khong sample duoc (Transient attachment + resolveTexture)");
        if (desc.sampleCount > m_caps.maxSampleCount) {
            TE_LOG_WARN("gles", "MSAA %u > GL_MAX_SAMPLES %u: ha xuong", desc.sampleCount, m_caps.maxSampleCount);
            t.desc.sampleCount = m_caps.maxSampleCount;
        }
    }
    if (msaa || (depth && !has(desc.usage, TextureUsage::Sampled) && desc.type == TextureType::Tex2D &&
                 desc.mipLevels == 1 && desc.arrayLayers == 1)) {
        t.renderbuffer = true;
        gl.glGenRenderbuffers(1, &t.id);
        gl.glBindRenderbuffer(GL_RENDERBUFFER, t.id);
        if (t.desc.sampleCount > 1) {
            gl.glRenderbufferStorageMultisample(GL_RENDERBUFFER, static_cast<GLsizei>(t.desc.sampleCount), g.internalFormat,
                                                static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height));
        } else {
            gl.glRenderbufferStorage(GL_RENDERBUFFER, g.internalFormat, static_cast<GLsizei>(desc.width),
                                     static_cast<GLsizei>(desc.height));
        }
    } else {
        switch (desc.type) {
        case TextureType::Tex2D: t.target = GL_TEXTURE_2D; break;
        case TextureType::Tex2DArray: t.target = GL_TEXTURE_2D_ARRAY; break;
        case TextureType::TexCube: t.target = GL_TEXTURE_CUBE_MAP; break;
        case TextureType::Tex3D: t.target = GL_TEXTURE_3D; break;
        }
        gl.glGenTextures(1, &t.id);
        gl.glBindTexture(t.target, t.id);
        if (t.target == GL_TEXTURE_2D || t.target == GL_TEXTURE_CUBE_MAP) {
            gl.glTexStorage2D(t.target, static_cast<GLsizei>(desc.mipLevels), g.internalFormat,
                              static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height));
        } else {
            const u32 d = t.target == GL_TEXTURE_3D ? desc.depth : desc.arrayLayers;
            gl.glTexStorage3D(t.target, static_cast<GLsizei>(desc.mipLevels), g.internalFormat,
                              static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height),
                              static_cast<GLsizei>(d));
        }
        gl.glTexParameteri(t.target, GL_TEXTURE_MIN_FILTER, desc.mipLevels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        gl.glTexParameteri(t.target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexParameteri(t.target, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(desc.mipLevels - 1));
        if (desc.format == Format::BGRA8_UNORM || desc.format == Format::BGRA8_SRGB) {
            // Du lieu BGRA upload vao RGBA8: swizzle khi sample de mau dung (render target BGRA thi khong).
            gl.glTexParameteri(t.target, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
            gl.glTexParameteri(t.target, GL_TEXTURE_SWIZZLE_B, GL_RED);
        }
    }
    ++m_stats.textures;
    m_stats.textureBytes += t.bytes;
    return m_textures.insert(t);
}

void Gles3Device::destroyTexture(TextureHandle h) {
    if (TextureRes* t = m_textures.get(h)) {
        if (!t->swapchain) {
            invalidateFramebuffers(t->id, t->renderbuffer);
            if (t->renderbuffer) {
                gl.glDeleteRenderbuffers(1, &t->id);
            } else {
                gl.glDeleteTextures(1, &t->id);
            }
        }
        m_stats.textureBytes -= t->bytes;
        --m_stats.textures;
        m_textures.erase(h);
    }
}

SamplerHandle Gles3Device::createSampler(const SamplerDesc& desc) {
    SamplerRes s;
    gl.glGenSamplers(1, &s.id);
    GLint minF;
    if (desc.minFilter == Filter::Nearest) {
        minF = desc.mipFilter == Filter::Nearest ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_LINEAR;
    } else {
        minF = desc.mipFilter == Filter::Nearest ? GL_LINEAR_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_LINEAR;
    }
    gl.glSamplerParameteri(s.id, GL_TEXTURE_MIN_FILTER, minF);
    gl.glSamplerParameteri(s.id, GL_TEXTURE_MAG_FILTER, desc.magFilter == Filter::Nearest ? GL_NEAREST : GL_LINEAR);
    gl.glSamplerParameteri(s.id, GL_TEXTURE_WRAP_S, static_cast<GLint>(wrapOf(desc.addressU)));
    gl.glSamplerParameteri(s.id, GL_TEXTURE_WRAP_T, static_cast<GLint>(wrapOf(desc.addressV)));
    gl.glSamplerParameteri(s.id, GL_TEXTURE_WRAP_R, static_cast<GLint>(wrapOf(desc.addressW)));
    if (m_anisotropy && desc.maxAnisotropy > 1.0f) {
        gl.glSamplerParameterf(s.id, kTextureMaxAnisotropy,
                               desc.maxAnisotropy < m_maxAnisotropy ? desc.maxAnisotropy : m_maxAnisotropy);
    }
    if (desc.compareEnable) {
        gl.glSamplerParameteri(s.id, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        gl.glSamplerParameteri(s.id, GL_TEXTURE_COMPARE_FUNC, static_cast<GLint>(compareFunc(desc.compareOp)));
    }
    ++m_stats.samplers;
    return m_samplers.insert(s);
}

void Gles3Device::destroySampler(SamplerHandle h) {
    if (SamplerRes* s = m_samplers.get(h)) {
        gl.glDeleteSamplers(1, &s->id);
        --m_stats.samplers;
        m_samplers.erase(h);
    }
}

// ---------------------------------------------------------------------------
// Shaders & pipelines
// ---------------------------------------------------------------------------
ShaderHandle Gles3Device::createShader(const ShaderDesc& desc) {
    TE_ASSERT(desc.stage != ShaderStage::Compute, "GLES 3.0 khong co compute");
    if (desc.bytecode.empty() || desc.bytecode[desc.bytecode.size() - 1] != 0) {
        TE_LOG_ERROR("gles", "createShader '%s': bytecode phai la GLSL ES NUL-terminated (k_*_glsl)",
                     desc.debugName ? desc.debugName : "?");
        return {};
    }
    ShaderRes s;
    s.stage = desc.stage;
    s.id = gl.glCreateShader(desc.stage == ShaderStage::Vertex ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
    const GLchar* src = reinterpret_cast<const GLchar*>(desc.bytecode.data());
    gl.glShaderSource(s.id, 1, &src, nullptr);
    gl.glCompileShader(s.id);
    GLint ok = 0;
    gl.glGetShaderiv(s.id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLsizei len = 0;
        gl.glGetShaderInfoLog(s.id, sizeof(log), &len, log);
        TE_LOG_ERROR("gles", "Compile shader '%s' that bai:\n%.*s", desc.debugName ? desc.debugName : "?", len, log);
        gl.glDeleteShader(s.id);
        return {};
    }
    ++m_stats.shaders;
    return m_shaders.insert(s);
}

void Gles3Device::destroyShader(ShaderHandle h) {
    if (ShaderRes* s = m_shaders.get(h)) {
        gl.glDeleteShader(s->id); // program da link giu ban sao
        --m_stats.shaders;
        m_shaders.erase(h);
    }
}

bool Gles3Device::linkProgram(ProgramRes& p, GLuint vs, GLuint fs) {
    p.id = gl.glCreateProgram();
    gl.glAttachShader(p.id, vs);
    if (fs) {
        gl.glAttachShader(p.id, fs);
    }
    gl.glLinkProgram(p.id);
    GLint ok = 0;
    gl.glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLsizei len = 0;
        gl.glGetProgramInfoLog(p.id, sizeof(log), &len, log);
        TE_LOG_ERROR("gles", "Link program that bai:\n%.*s", len, log);
        gl.glDeleteProgram(p.id);
        p.id = 0;
        return false;
    }
    gl.glUseProgram(p.id);
    // UBO: ten block te_u<set>_<binding> -> binding point tang dan
    GLint blocks = 0;
    gl.glGetProgramiv(p.id, GL_ACTIVE_UNIFORM_BLOCKS, &blocks);
    char name[128];
    for (GLint i = 0; i < blocks; ++i) {
        GLsizei len = 0;
        gl.glGetActiveUniformBlockName(p.id, static_cast<GLuint>(i), sizeof(name), &len, name);
        unsigned set = 0, binding = 0;
        if (std::sscanf(name, "te_u%u_%u", &set, &binding) != 2) {
            TE_LOG_WARN("gles", "Uniform block '%s' khong theo quy uoc te_u<set>_<binding> (dung te_spv2glsl)", name);
            continue;
        }
        if (p.uboCount >= kMaxUboSlots) {
            TE_LOG_ERROR("gles", "Qua %u uniform block", kMaxUboSlots);
            break;
        }
        UboSlot& s = p.ubos[p.uboCount];
        s.set = static_cast<u8>(set);
        s.binding = static_cast<u8>(binding);
        s.point = static_cast<u8>(p.uboCount);
        gl.glUniformBlockBinding(p.id, static_cast<GLuint>(i), s.point);
        ++p.uboCount;
    }
    // Sampler: te_c<set>_<binding> hoac te_t<set>_<binding>_s<sset>_<sbinding> -> texture unit tang dan
    GLint uniforms = 0;
    gl.glGetProgramiv(p.id, GL_ACTIVE_UNIFORMS, &uniforms);
    for (GLint i = 0; i < uniforms; ++i) {
        GLsizei len = 0;
        GLint size = 0;
        GLenum type = 0;
        gl.glGetActiveUniform(p.id, static_cast<GLuint>(i), sizeof(name), &len, &size, &type, name);
        if (!isSamplerType(type)) {
            continue;
        }
        unsigned set = 0, binding = 0, sset = 0xFF, sbinding = 0;
        if (std::sscanf(name, "te_t%u_%u_s%u_%u", &set, &binding, &sset, &sbinding) != 4 &&
            std::sscanf(name, "te_c%u_%u", &set, &binding) != 2) {
            TE_LOG_WARN("gles", "Sampler '%s' khong theo quy uoc te_c/te_t (dung te_spv2glsl)", name);
            continue;
        }
        if (p.texCount >= kMaxTexUnits) {
            TE_LOG_ERROR("gles", "Qua %u texture unit", kMaxTexUnits);
            break;
        }
        TexUnit& t = p.texs[p.texCount];
        t.set = static_cast<u8>(set);
        t.binding = static_cast<u8>(binding);
        t.samplerSet = static_cast<u8>(sset);
        t.samplerBinding = static_cast<u8>(sbinding);
        t.unit = static_cast<u8>(p.texCount);
        gl.glUniform1i(gl.glGetUniformLocation(p.id, name), static_cast<GLint>(t.unit));
        ++p.texCount;
    }
    p.flipLoc = gl.glGetUniformLocation(p.id, "te_flipY");
    p.flipCur = 0.0f;
    gl.glUseProgram(0);
    return true;
}

void Gles3Device::releaseProgram(u32 index) {
    ProgramRes& p = m_programs[index];
    if (p.refs > 0 && --p.refs == 0) {
        gl.glDeleteProgram(p.id);
        p.id = 0;
        p.vs = p.fs = {};
    }
}

PipelineHandle Gles3Device::createRenderPipeline(const RenderPipelineDesc& desc) {
    TE_ASSERT(desc.vertex.isValid(), "render pipeline can vertex shader");
    TE_ASSERT(desc.bindGroupLayouts.size() <= m_caps.maxBoundBindGroups);
    TE_ASSERT(desc.vertexBindings.size() <= kMaxVertexBindings && desc.vertexAttributes.size() <= kMaxVertexAttributes);
    const ShaderRes* vs = m_shaders.get(desc.vertex);
    const ShaderRes* fs = m_shaders.get(desc.fragment);
    if (!vs) {
        return {};
    }
    // Program cache theo cap shader
    u32 progIndex = ~0u;
    for (usize i = 0; i < m_programs.size(); ++i) {
        if (m_programs[i].id && m_programs[i].vs == desc.vertex && m_programs[i].fs == desc.fragment) {
            progIndex = static_cast<u32>(i);
            break;
        }
    }
    if (progIndex == ~0u) {
        for (usize i = 0; i < m_programs.size(); ++i) {
            if (!m_programs[i].id) {
                progIndex = static_cast<u32>(i); // slot trong
                break;
            }
        }
        if (progIndex == ~0u) {
            m_programs.pushBack(ProgramRes{});
            progIndex = static_cast<u32>(m_programs.size() - 1);
        }
        ProgramRes p;
        p.vs = desc.vertex;
        p.fs = desc.fragment;
        if (!linkProgram(p, vs->id, fs ? fs->id : 0)) {
            return {};
        }
        m_programs[progIndex] = p;
    }
    ++m_programs[progIndex].refs;

    PipelineRes p;
    p.program = progIndex;
    p.bindingCount = static_cast<u32>(desc.vertexBindings.size());
    for (u32 i = 0; i < p.bindingCount; ++i) {
        p.bindings[i] = desc.vertexBindings[i];
    }
    p.attrCount = static_cast<u32>(desc.vertexAttributes.size());
    for (u32 i = 0; i < p.attrCount; ++i) {
        p.attrs[i] = desc.vertexAttributes[i];
        TE_ASSERT(p.attrs[i].location < kMaxVertexAttributes && p.attrs[i].binding < p.bindingCount);
    }
    p.topology = topologyOf(desc.topology);
    p.cull = desc.cullMode;
    p.front = desc.frontFace;
    p.depthTest = desc.depthStencil.format != Format::Undefined && desc.depthStencil.depthTest;
    p.depthWrite = desc.depthStencil.format != Format::Undefined && desc.depthStencil.depthWrite;
    p.depthFunc = compareFunc(desc.depthStencil.depthCompare);
    p.alphaToCoverage = desc.alphaToCoverage && desc.sampleCount > 1;
    if (!desc.colorTargets.empty()) {
        const ColorTargetState& c = desc.colorTargets[0];
        p.blend = c.blendEnable;
        p.srcColor = blendFactor(c.srcColor);
        p.dstColor = blendFactor(c.dstColor);
        p.srcAlpha = blendFactor(c.srcAlpha);
        p.dstAlpha = blendFactor(c.dstAlpha);
        p.colorOp = blendOp(c.colorOp);
        p.alphaOp = blendOp(c.alphaOp);
        p.writeMask = c.writeMask;
    }
    ++m_stats.pipelines;
    return m_pipelines.insert(p);
}

PipelineHandle Gles3Device::createComputePipeline(const ComputePipelineDesc&) {
    TE_LOG_ERROR("gles", "createComputePipeline: GLES 3.0 khong co compute (caps.compute = false)");
    return {};
}

void Gles3Device::destroyPipeline(PipelineHandle h) {
    if (PipelineRes* p = m_pipelines.get(h)) {
        releaseProgram(p->program);
        --m_stats.pipelines;
        m_pipelines.erase(h);
    }
}

// ---------------------------------------------------------------------------
// Bind groups
// ---------------------------------------------------------------------------
BindGroupLayoutHandle Gles3Device::createBindGroupLayout(const BindGroupLayoutDesc& desc) {
    LayoutRes l(systemAllocator());
    for (const BindGroupLayoutEntry& e : desc.entries) {
        TE_ASSERT(e.type != BindingType::StorageBuffer && e.type != BindingType::InputAttachment,
                  "GLES3: khong ho tro storage buffer / input attachment");
        l.entries.pushBack(LayoutEntry{static_cast<u8>(e.binding), e.type});
        if (e.type == BindingType::UniformBufferDynamic) {
            ++l.dynamicCount;
        }
    }
    return m_layouts.insert(std::move(l));
}

BindGroupHandle Gles3Device::createBindGroup(const BindGroupDesc& desc) {
    const LayoutRes* layout = m_layouts.get(desc.layout);
    TE_ASSERT(layout, "bind group layout khong hop le");
    if (!layout) {
        return {};
    }
    GroupRes g(systemAllocator());
    u32 dyn = 0;
    for (const LayoutEntry& le : layout->entries) { // theo thu tu layout -> dynamic index theo hang binding
        for (const BindGroupEntry& e : desc.entries) {
            if (e.binding == le.binding) {
                GroupEntry ge;
                ge.entry = e;
                ge.type = le.type;
                ge.dynamicIndex = le.type == BindingType::UniformBufferDynamic ? dyn++ : 0;
                g.entries.pushBack(ge);
                break;
            }
        }
    }
    ++m_stats.bindGroups;
    return m_groups.insert(std::move(g));
}

void Gles3Device::destroyBindGroupLayout(BindGroupLayoutHandle h) { m_layouts.erase(h); }
void Gles3Device::destroyBindGroup(BindGroupHandle h) {
    if (m_groups.erase(h)) {
        --m_stats.bindGroups;
    }
}

// ---------------------------------------------------------------------------
// Framebuffer cache
// ---------------------------------------------------------------------------
GLuint Gles3Device::getFramebuffer(const FboKey& key) {
    for (FboEntry& e : m_fbos) {
        if (std::memcmp(&e.key, &key, sizeof(key)) == 0) {
            e.lastUsedFrame = m_frameIndex;
            return e.fbo;
        }
    }
    FboEntry e;
    e.key = key;
    e.lastUsedFrame = m_frameIndex;
    gl.glGenFramebuffers(1, &e.fbo);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, e.fbo);
    GLenum drawBufs[kMaxColorAttachments];
    for (u32 i = 0; i < key.colorCount; ++i) {
        drawBufs[i] = GL_COLOR_ATTACHMENT0 + i;
        // Tim texture theo id de biet target/layer
        bool attached = false;
        const bool wantRb = (key.rbMask & (1u << i)) != 0;
        m_textures.forEach([&](TextureHandle, TextureRes& t) {
            if (attached || t.swapchain || t.id != key.color[i] || t.renderbuffer != wantRb) {
                return;
            }
            if (t.renderbuffer) {
                gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_RENDERBUFFER, t.id);
            } else if (t.target == GL_TEXTURE_2D) {
                gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, t.id,
                                          static_cast<GLint>(key.mip[i]));
            } else if (t.target == GL_TEXTURE_CUBE_MAP) {
                gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i,
                                          GL_TEXTURE_CUBE_MAP_POSITIVE_X + key.layer[i], t.id,
                                          static_cast<GLint>(key.mip[i]));
            } else {
                gl.glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, t.id,
                                             static_cast<GLint>(key.mip[i]), static_cast<GLint>(key.layer[i]));
            }
            attached = true;
        });
    }
    if (key.depth) {
        const bool wantRb = (key.rbMask & kFboDepthRbBit) != 0;
        m_textures.forEach([&](TextureHandle, TextureRes& t) {
            if (t.swapchain || t.id != key.depth || t.renderbuffer != wantRb) {
                return;
            }
            const GLenum att = (t.desc.format == Format::D24_UNORM_S8_UINT || t.desc.format == Format::D32_FLOAT_S8_UINT)
                                   ? GL_DEPTH_STENCIL_ATTACHMENT
                                   : GL_DEPTH_ATTACHMENT;
            if (t.renderbuffer) {
                gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER, att, GL_RENDERBUFFER, t.id);
            } else {
                gl.glFramebufferTexture2D(GL_FRAMEBUFFER, att, GL_TEXTURE_2D, t.id, 0);
            }
        });
    }
    if (key.colorCount) {
        gl.glDrawBuffers(static_cast<GLsizei>(key.colorCount), drawBufs);
    } else {
        gl.glDrawBuffers(0, nullptr);
    }
    const GLenum status = gl.glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        TE_LOG_ERROR("gles", "Framebuffer khong complete: 0x%x", static_cast<unsigned>(status));
    }
    m_fbos.pushBack(e);
    return e.fbo;
}

void Gles3Device::invalidateFramebuffers(GLuint id, bool renderbuffer) {
    for (usize i = 0; i < m_fbos.size();) {
        const FboKey& k = m_fbos[i].key;
        bool hit = k.depth == id && ((k.rbMask & kFboDepthRbBit) != 0) == renderbuffer;
        for (u32 c = 0; c < k.colorCount; ++c) {
            hit = hit || (k.color[c] == id && ((k.rbMask & (1u << c)) != 0) == renderbuffer);
        }
        if (hit) {
            gl.glDeleteFramebuffers(1, &m_fbos[i].fbo);
            m_fbos.eraseSwap(i);
        } else {
            ++i;
        }
    }
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------
bool Gles3Device::beginFrame() {
    TE_ASSERT(!m_frameOpen, "beginFrame goi 2 lan");
    querySurfaceSize();
    if (TextureRes* sw = m_textures.get(m_swapchain)) {
        sw->desc.width = m_width ? m_width : 1;
        sw->desc.height = m_height ? m_height : 1;
    }
    if (!m_headless && (m_width == 0 || m_height == 0)) {
        return false;
    }
    m_stats.drawCalls = m_stats.dispatches = m_stats.renderPasses = 0;
    m_frameOpen = true;
    m_cmd.resetFrame();
    return true;
}

CommandList* Gles3Device::beginCommandList(QueueType) {
    TE_ASSERT(m_frameOpen, "beginCommandList ngoai frame");
    return &m_cmd;
}

void Gles3Device::submit(Span<CommandList* const>) {
    // GL immediate: lenh da thuc thi khi ghi.
}

void Gles3Device::endFrame() {
    TE_ASSERT(m_frameOpen, "endFrame khi chua beginFrame");
    m_frameOpen = false;
    if (!m_headless) {
        swapBuffers();
    } else {
        gl.glFlush();
    }
    ++m_frameIndex;
    // Don FBO lau khong dung
    for (usize i = 0; i < m_fbos.size();) {
        if (m_frameIndex - m_fbos[i].lastUsedFrame > 120) {
            gl.glDeleteFramebuffers(1, &m_fbos[i].fbo);
            m_fbos.eraseSwap(i);
        } else {
            ++i;
        }
    }
#if defined(TE_DEBUG)
    checkErrors(gl, "endFrame");
#endif
}

void Gles3Device::waitIdle() {
    if (gl.glFinish) {
        gl.glFinish();
    }
}

void Gles3Device::resize(u32 width, u32 height) {
    if (!m_headless && m_hostSwap) { // desktop: host bao kich thuoc moi; Android: eglQuerySurface
        m_width = width;
        m_height = height;
    }
}

// ---------------------------------------------------------------------------
// Readback
// ---------------------------------------------------------------------------
bool Gles3Device::readPixelsFromFbo(GLuint fbo, u32 w, u32 h, bool flip, Vector<u8>& out) {
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    gl.glReadBuffer(fbo ? GL_COLOR_ATTACHMENT0 : GL_BACK);
    out.resize(static_cast<usize>(w) * h * 4);
    gl.glReadPixels(0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h), GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    if (flip) {
        Vector<u8> row(systemAllocator(), MemTag::Rhi);
        row.resize(static_cast<usize>(w) * 4);
        for (u32 y = 0; y < h / 2; ++y) {
            u8* a = &out[static_cast<usize>(y) * w * 4];
            u8* b = &out[static_cast<usize>(h - 1 - y) * w * 4];
            std::memcpy(row.data(), a, row.size());
            std::memcpy(a, b, row.size());
            std::memcpy(b, row.data(), row.size());
        }
    }
    return true;
}

bool Gles3Device::readbackSwapchain(Vector<u8>& out, u32& w, u32& h) {
    if (m_headless) {
        return false;
    }
    gl.glFinish();
    w = m_width;
    h = m_height;
    return readPixelsFromFbo(0, w, h, true, out); // default FB: hang 0 cua GL la day man hinh
}

bool Gles3Device::readbackTexture(TextureHandle th, Vector<u8>& out, u32& w, u32& h) {
    const TextureRes* t = m_textures.get(th);
    if (!t || t->swapchain || t->renderbuffer || t->target != GL_TEXTURE_2D) {
        return false;
    }
    gl.glFinish();
    w = t->desc.width;
    h = t->desc.height;
    gl.glBindFramebuffer(GL_FRAMEBUFFER, m_readFbo);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->id, 0);
    const bool ok = readPixelsFromFbo(m_readFbo, w, h, false, out); // FBO: hang 0 = tren (xem gles3_common.h)
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (ok && (t->desc.format == Format::BGRA8_UNORM || t->desc.format == Format::BGRA8_SRGB)) {
        for (usize i = 0; i + 3 < out.size(); i += 4) {
            const u8 tmp = out[i];
            out[i] = out[i + 2];
            out[i + 2] = tmp;
        }
    }
    return ok;
}

} // namespace gl

Device* createGles3Device(const DeviceDesc& desc) {
    gl::Gles3Device* dev = new gl::Gles3Device();
    if (!dev->init(desc)) {
        delete dev;
        return nullptr;
    }
    return dev;
}

} // namespace te::rhi
