#pragma once
// Backend OpenGL ES 3.0: tap con cua RHI cho may yeu (docs/02 §4.3). GL la immediate -> command list thuc thi
// ngay khi ghi; submit() khong lam gi; endFrame() swap.
//
// Quy uoc toa do (khop Vulkan/Metal cua engine: goc tren-trai, NDC y+1 = hang 0):
//   - Ve vao FBO (texture): shader nhan gl_Position.y voi -1 (uniform te_flipY) -> NDC +1 roi vao hang 0 cua
//     texture; viewport/scissor giu nguyen so; front face dao (CCW <-> CW).
//   - Ve vao default framebuffer: te_flipY = +1, viewport/scissor y' = H - y - h; readback lat hang.
//   Nho vay render-to-texture + sample lai khong lech voi backend khac va khong ton blit.
// Depth di kem swapchain: GL khong gan duoc texture vao default framebuffer -> dung depth buffer cua window
// (EGL/SDL config co depth 24); DepthAttachment.texture bi bo qua khi mau la swapchain.
#include <te/core/assert.h>
#include <te/core/containers/slot_map.h>
#include <te/core/containers/vector.h>
#include <te/core/log.h>
#include <te/core/memory/allocator.h>
#include <te/rhi/rhi.h>

#define GL_GLES_PROTOTYPES 0
#include <GLES3/gl3.h>

#include <cstring>

namespace te::rhi::gl {

// Extension enum khong co trong gl3.h
constexpr GLenum kDebugOutput = 0x92E0;             // GL_DEBUG_OUTPUT_KHR
constexpr GLenum kDebugOutputSynchronous = 0x8242;  // GL_DEBUG_OUTPUT_SYNCHRONOUS_KHR
constexpr GLenum kDebugSeverityNotification = 0x826B;
constexpr GLenum kDebugSourceApplication = 0x824A;
constexpr GLenum kTextureMaxAnisotropy = 0x84FE;    // GL_TEXTURE_MAX_ANISOTROPY_EXT
constexpr GLenum kMaxTextureMaxAnisotropy = 0x84FF;
constexpr GLenum kCompressedRgbaS3tcDxt1 = 0x83F1;
constexpr GLenum kCompressedRgbaS3tcDxt5 = 0x83F3;
constexpr GLenum kCompressedRgbaBptcUnorm = 0x8E8C;
constexpr GLenum kCompressedRgbaAstc4x4 = 0x93B0;
constexpr GLenum kCompressedRgbaAstc6x6 = 0x93B4;
constexpr GLenum kCompressedRgbaAstc8x8 = 0x93B7;
constexpr GLenum kCompressedSrgb8Alpha8Astc4x4 = 0x93D0;
constexpr GLenum kCompressedSrgb8Alpha8Astc6x6 = 0x93D4;
constexpr GLenum kCompressedSrgb8Alpha8Astc8x8 = 0x93D7;

typedef void(GL_APIENTRY* DebugProc)(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length,
                                     const GLchar* message, const void* userParam);
typedef void(GL_APIENTRY* PFNDEBUGMESSAGECALLBACK)(DebugProc callback, const void* userParam);
typedef void(GL_APIENTRY* PFNPUSHDEBUGGROUP)(GLenum source, GLuint id, GLsizei length, const GLchar* message);
typedef void(GL_APIENTRY* PFNPOPDEBUGGROUP)(void);

// Danh sach ham GL dung trong backend (X-macro). Nap qua getProcAddress (khong link libGLESv3).
#define TE_GL_FUNCS(X)                                                                                              \
    X(PFNGLGETSTRINGPROC, glGetString)                                                                              \
    X(PFNGLGETSTRINGIPROC, glGetStringi)                                                                            \
    X(PFNGLGETINTEGERVPROC, glGetIntegerv)                                                                          \
    X(PFNGLGETFLOATVPROC, glGetFloatv)                                                                              \
    X(PFNGLGETERRORPROC, glGetError)                                                                                \
    X(PFNGLENABLEPROC, glEnable)                                                                                    \
    X(PFNGLDISABLEPROC, glDisable)                                                                                  \
    X(PFNGLVIEWPORTPROC, glViewport)                                                                                \
    X(PFNGLSCISSORPROC, glScissor)                                                                                  \
    X(PFNGLDEPTHRANGEFPROC, glDepthRangef)                                                                          \
    X(PFNGLCLEARBUFFERFVPROC, glClearBufferfv)                                                                      \
    X(PFNGLCOLORMASKPROC, glColorMask)                                                                              \
    X(PFNGLDEPTHMASKPROC, glDepthMask)                                                                              \
    X(PFNGLDEPTHFUNCPROC, glDepthFunc)                                                                              \
    X(PFNGLCULLFACEPROC, glCullFace)                                                                                \
    X(PFNGLFRONTFACEPROC, glFrontFace)                                                                              \
    X(PFNGLBLENDFUNCSEPARATEPROC, glBlendFuncSeparate)                                                              \
    X(PFNGLBLENDEQUATIONSEPARATEPROC, glBlendEquationSeparate)                                                      \
    X(PFNGLGENBUFFERSPROC, glGenBuffers)                                                                            \
    X(PFNGLDELETEBUFFERSPROC, glDeleteBuffers)                                                                      \
    X(PFNGLBINDBUFFERPROC, glBindBuffer)                                                                            \
    X(PFNGLBUFFERDATAPROC, glBufferData)                                                                            \
    X(PFNGLBUFFERSUBDATAPROC, glBufferSubData)                                                                      \
    X(PFNGLBINDBUFFERRANGEPROC, glBindBufferRange)                                                                  \
    X(PFNGLMAPBUFFERRANGEPROC, glMapBufferRange)                                                                    \
    X(PFNGLUNMAPBUFFERPROC, glUnmapBuffer)                                                                          \
    X(PFNGLCOPYBUFFERSUBDATAPROC, glCopyBufferSubData)                                                              \
    X(PFNGLGENTEXTURESPROC, glGenTextures)                                                                          \
    X(PFNGLDELETETEXTURESPROC, glDeleteTextures)                                                                    \
    X(PFNGLBINDTEXTUREPROC, glBindTexture)                                                                          \
    X(PFNGLACTIVETEXTUREPROC, glActiveTexture)                                                                      \
    X(PFNGLTEXSTORAGE2DPROC, glTexStorage2D)                                                                        \
    X(PFNGLTEXSTORAGE3DPROC, glTexStorage3D)                                                                        \
    X(PFNGLTEXSUBIMAGE2DPROC, glTexSubImage2D)                                                                      \
    X(PFNGLTEXSUBIMAGE3DPROC, glTexSubImage3D)                                                                      \
    X(PFNGLCOMPRESSEDTEXSUBIMAGE2DPROC, glCompressedTexSubImage2D)                                                  \
    X(PFNGLCOMPRESSEDTEXSUBIMAGE3DPROC, glCompressedTexSubImage3D)                                                  \
    X(PFNGLTEXPARAMETERIPROC, glTexParameteri)                                                                      \
    X(PFNGLPIXELSTOREIPROC, glPixelStorei)                                                                          \
    X(PFNGLGENSAMPLERSPROC, glGenSamplers)                                                                          \
    X(PFNGLDELETESAMPLERSPROC, glDeleteSamplers)                                                                    \
    X(PFNGLBINDSAMPLERPROC, glBindSampler)                                                                          \
    X(PFNGLSAMPLERPARAMETERIPROC, glSamplerParameteri)                                                              \
    X(PFNGLSAMPLERPARAMETERFPROC, glSamplerParameterf)                                                              \
    X(PFNGLGENRENDERBUFFERSPROC, glGenRenderbuffers)                                                                \
    X(PFNGLDELETERENDERBUFFERSPROC, glDeleteRenderbuffers)                                                          \
    X(PFNGLBINDRENDERBUFFERPROC, glBindRenderbuffer)                                                                \
    X(PFNGLRENDERBUFFERSTORAGEPROC, glRenderbufferStorage)                                                          \
    X(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC, glRenderbufferStorageMultisample)                                    \
    X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer)                                                                  \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers)                                                                  \
    X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers)                                                            \
    X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer)                                                                  \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D)                                                        \
    X(PFNGLFRAMEBUFFERTEXTURELAYERPROC, glFramebufferTextureLayer)                                                  \
    X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, glFramebufferRenderbuffer)                                                  \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus)                                                    \
    X(PFNGLDRAWBUFFERSPROC, glDrawBuffers)                                                                          \
    X(PFNGLREADBUFFERPROC, glReadBuffer)                                                                            \
    X(PFNGLINVALIDATEFRAMEBUFFERPROC, glInvalidateFramebuffer)                                                      \
    X(PFNGLREADPIXELSPROC, glReadPixels)                                                                            \
    X(PFNGLCREATESHADERPROC, glCreateShader)                                                                        \
    X(PFNGLDELETESHADERPROC, glDeleteShader)                                                                        \
    X(PFNGLSHADERSOURCEPROC, glShaderSource)                                                                        \
    X(PFNGLCOMPILESHADERPROC, glCompileShader)                                                                      \
    X(PFNGLGETSHADERIVPROC, glGetShaderiv)                                                                          \
    X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog)                                                                \
    X(PFNGLCREATEPROGRAMPROC, glCreateProgram)                                                                      \
    X(PFNGLDELETEPROGRAMPROC, glDeleteProgram)                                                                      \
    X(PFNGLATTACHSHADERPROC, glAttachShader)                                                                        \
    X(PFNGLLINKPROGRAMPROC, glLinkProgram)                                                                          \
    X(PFNGLGETPROGRAMIVPROC, glGetProgramiv)                                                                        \
    X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog)                                                              \
    X(PFNGLUSEPROGRAMPROC, glUseProgram)                                                                            \
    X(PFNGLGETACTIVEUNIFORMBLOCKNAMEPROC, glGetActiveUniformBlockName)                                              \
    X(PFNGLUNIFORMBLOCKBINDINGPROC, glUniformBlockBinding)                                                          \
    X(PFNGLGETACTIVEUNIFORMPROC, glGetActiveUniform)                                                                \
    X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation)                                                            \
    X(PFNGLUNIFORM1IPROC, glUniform1i)                                                                              \
    X(PFNGLUNIFORM1FPROC, glUniform1f)                                                                              \
    X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays)                                                                  \
    X(PFNGLDELETEVERTEXARRAYSPROC, glDeleteVertexArrays)                                                            \
    X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray)                                                                  \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray)                                                  \
    X(PFNGLDISABLEVERTEXATTRIBARRAYPROC, glDisableVertexAttribArray)                                                \
    X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer)                                                          \
    X(PFNGLVERTEXATTRIBIPOINTERPROC, glVertexAttribIPointer)                                                        \
    X(PFNGLVERTEXATTRIBDIVISORPROC, glVertexAttribDivisor)                                                          \
    X(PFNGLDRAWARRAYSPROC, glDrawArrays)                                                                            \
    X(PFNGLDRAWARRAYSINSTANCEDPROC, glDrawArraysInstanced)                                                          \
    X(PFNGLDRAWELEMENTSPROC, glDrawElements)                                                                        \
    X(PFNGLDRAWELEMENTSINSTANCEDPROC, glDrawElementsInstanced)                                                      \
    X(PFNGLFINISHPROC, glFinish)                                                                                    \
    X(PFNGLFLUSHPROC, glFlush)

struct Funcs {
#define TE_GL_DECL(type, name) type name = nullptr;
    TE_GL_FUNCS(TE_GL_DECL)
#undef TE_GL_DECL
    // Extension (co the null)
    PFNDEBUGMESSAGECALLBACK debugMessageCallback = nullptr;
    PFNPUSHDEBUGGROUP pushDebugGroup = nullptr;
    PFNPOPDEBUGGROUP popDebugGroup = nullptr;
};

using GetProcFn = void* (*)(const char* name);
// Nap toan bo ham core; tra ve ten ham dau tien bi thieu (nullptr neu du).
const char* loadFuncs(Funcs& f, GetProcFn getProc);

// Tai nguyen -----------------------------------------------------------------
struct BufferRes {
    BufferDesc desc;
    GLuint id = 0;
    u8* shadow = nullptr; // CpuToGpu/GpuToCpu: ban sao CPU cho map/unmap
    bool mapped = false;
};
struct TextureRes {
    TextureDesc desc;
    GLuint id = 0;
    GLenum target = GL_TEXTURE_2D;
    GLenum internalFormat = GL_RGBA8;
    bool renderbuffer = false; // depth khong sample hoac MSAA (khong sample duoc) -> renderbuffer
    bool swapchain = false;    // default framebuffer
    u64 bytes = 0;
};
struct SamplerRes {
    GLuint id = 0;
};
struct ShaderRes {
    GLuint id = 0;
    ShaderStage stage = ShaderStage::Vertex;
};
struct LayoutEntry {
    u8 binding = 0;
    BindingType type = BindingType::UniformBuffer;
};
struct LayoutRes {
    Vector<LayoutEntry> entries;
    u32 dynamicCount = 0;
    explicit LayoutRes(IAllocator& a) : entries(a, MemTag::Rhi) {}
    LayoutRes(LayoutRes&&) noexcept = default;
    LayoutRes& operator=(LayoutRes&&) noexcept = default;
};
struct GroupEntry {
    BindGroupEntry entry;
    BindingType type = BindingType::UniformBuffer;
    u32 dynamicIndex = 0; // thu tu trong dynamicOffsets (UniformBufferDynamic)
};
struct GroupRes {
    Vector<GroupEntry> entries;
    explicit GroupRes(IAllocator& a) : entries(a, MemTag::Rhi) {}
    GroupRes(GroupRes&&) noexcept = default;
    GroupRes& operator=(GroupRes&&) noexcept = default;
};

// Program da link + bang map (set, binding) -> binding point UBO / texture unit (doc tu ten te_u/te_c/te_t).
struct UboSlot {
    u8 set = 0, binding = 0, point = 0;
};
struct TexUnit {
    u8 set = 0, binding = 0;                // texture
    u8 samplerSet = 0xFF, samplerBinding = 0; // 0xFF: sampler cung entry voi texture (sampler2D ket hop)
    u8 unit = 0;
};
constexpr u32 kMaxUboSlots = 24;
constexpr u32 kMaxTexUnits = 16;
struct ProgramRes {
    GLuint id = 0;
    ShaderHandle vs, fs;
    u32 refs = 0;
    UboSlot ubos[kMaxUboSlots];
    u32 uboCount = 0;
    TexUnit texs[kMaxTexUnits];
    u32 texCount = 0;
    GLint flipLoc = -1;
    f32 flipCur = 0.0f; // gia tri te_flipY dang gan (0 = chua gan)
};

constexpr u32 kMaxVertexBindings = 8;
constexpr u32 kMaxVertexAttributes = 16;
struct PipelineRes {
    u32 program = 0; // index vao m_programs
    VertexBinding bindings[kMaxVertexBindings];
    u32 bindingCount = 0;
    VertexAttribute attrs[kMaxVertexAttributes];
    u32 attrCount = 0;
    GLenum topology = GL_TRIANGLES;
    CullMode cull = CullMode::Back;
    FrontFace front = FrontFace::CCW;
    bool depthTest = true, depthWrite = true;
    GLenum depthFunc = GL_GEQUAL;
    bool blend = false;
    GLenum srcColor = GL_SRC_ALPHA, dstColor = GL_ONE_MINUS_SRC_ALPHA, srcAlpha = GL_ONE, dstAlpha = GL_ONE_MINUS_SRC_ALPHA;
    GLenum colorOp = GL_FUNC_ADD, alphaOp = GL_FUNC_ADD;
    u8 writeMask = 0xF;
    bool alphaToCoverage = false; // GL_SAMPLE_ALPHA_TO_COVERAGE (chi co tac dung tren FBO MSAA)
};

// FBO cache theo attachment
constexpr u32 kMaxColorAttachments = 4;
struct FboKey {
    GLuint color[kMaxColorAttachments] = {};
    u32 mip[kMaxColorAttachments] = {};
    u32 layer[kMaxColorAttachments] = {};
    GLuint depth = 0;
    u32 colorCount = 0;
    // Renderbuffer va texture la 2 khong gian id rieng: bit i = color i la renderbuffer, bit 31 = depth la renderbuffer.
    u32 rbMask = 0;
};
constexpr u32 kFboDepthRbBit = 1u << 31;
struct FboEntry {
    FboKey key;
    GLuint fbo = 0;
    u64 lastUsedFrame = 0;
};

class Gles3Device;

class Gles3CommandList final : public CommandList {
public:
    explicit Gles3CommandList(Gles3Device& dev) : m_dev(dev) {}
    void beginRenderPass(const RenderPassDesc& desc) override;
    void nextSubpass() override;
    void endRenderPass() override;
    void setViewport(f32 x, f32 y, f32 w, f32 h, f32 minDepth, f32 maxDepth) override;
    void setScissor(i32 x, i32 y, u32 w, u32 h) override;
    void setPipeline(PipelineHandle pipeline) override;
    void setBindGroup(u32 set, BindGroupHandle group, Span<const u32> dynamicOffsets) override;
    void setVertexBuffer(u32 slot, BufferHandle buffer, u64 offset) override;
    void setIndexBuffer(BufferHandle buffer, IndexFormat format, u64 offset) override;
    void draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) override;
    void drawIndexed(u32 indexCount, u32 instanceCount, u32 firstIndex, i32 vertexOffset, u32 firstInstance) override;
    void drawIndexedIndirect(BufferHandle args, u64 offset, u32 drawCount, u32 stride) override;
    void dispatch(u32 x, u32 y, u32 z) override;
    void copyBuffer(BufferHandle src, u64 srcOffset, BufferHandle dst, u64 dstOffset, u64 size) override;
    void copyBufferToTexture(BufferHandle src, u64 srcOffset, TextureHandle dst, u32 mip, u32 layer) override;
    void pushDebugGroup(const char* name) override;
    void popDebugGroup() override;

    void resetFrame();

private:
    bool prepareDraw();
    void applyPipelineState();
    void applyVertexState(i32 vertexOffset);
    void applyBindings();
    void invalidate(bool begin, const RenderPassDesc& desc);

    Gles3Device& m_dev;
    // Trang thai pass
    bool m_inPass = false;
    bool m_defaultFb = false;
    // Huong anh cua pass: true = hang 0 o duoi nhu default framebuffer (FB 0, hoac FBO MSAA resolve ra swapchain: blit
    // resolve khong duoc lat Y nen ve san theo huong swapchain); false = FBO thuong (hang 0 o tren, te_flipY = -1).
    bool m_bottomUp = false;
    GLuint m_passFbo = 0; // FBO cua pass (0 = default framebuffer); dung de resolve MSAA o endRenderPass
    u32 m_passW = 0, m_passH = 0;
    RenderPassDesc m_passDesc{};
    ColorAttachment m_passColors[kMaxColorAttachments];
    // Trang thai ve
    PipelineHandle m_pipeline;
    bool m_pipelineDirty = true;
    BindGroupHandle m_groups[4];
    u32 m_dynOffsets[4][8] = {};
    u32 m_dynCount[4] = {};
    bool m_bindingsDirty = true;
    BufferHandle m_vertexBuffers[kMaxVertexBindings];
    u64 m_vertexOffsets[kMaxVertexBindings] = {};
    bool m_vertexDirty = true;
    i32 m_vertexOffsetApplied = 0;
    u32 m_enabledAttribs = 0; // bitmask location
    BufferHandle m_indexBuffer;
    GLenum m_indexType = GL_UNSIGNED_SHORT;
    u64 m_indexOffset = 0;
    u32 m_indexSize = 2;
};

class Gles3Device final : public Device {
public:
    Gles3Device();
    ~Gles3Device() override;
    bool init(const DeviceDesc& desc);

    const DeviceCaps& caps() const override { return m_caps; }
    const DeviceStats& stats() const override { return m_stats; }

    BufferHandle createBuffer(const BufferDesc& desc, Span<const u8> initialData) override;
    TextureHandle createTexture(const TextureDesc& desc) override;
    SamplerHandle createSampler(const SamplerDesc& desc) override;
    ShaderHandle createShader(const ShaderDesc& desc) override;
    PipelineHandle createRenderPipeline(const RenderPipelineDesc& desc) override;
    PipelineHandle createComputePipeline(const ComputePipelineDesc& desc) override;
    BindGroupLayoutHandle createBindGroupLayout(const BindGroupLayoutDesc& desc) override;
    BindGroupHandle createBindGroup(const BindGroupDesc& desc) override;
    void destroyBuffer(BufferHandle h) override;
    void destroyTexture(TextureHandle h) override;
    void destroySampler(SamplerHandle h) override;
    void destroyShader(ShaderHandle h) override;
    void destroyPipeline(PipelineHandle h) override;
    void destroyBindGroupLayout(BindGroupLayoutHandle h) override;
    void destroyBindGroup(BindGroupHandle h) override;
    void* mapBuffer(BufferHandle h) override;
    void unmapBuffer(BufferHandle h) override;

    bool beginFrame() override;
    TextureHandle swapchainTexture() override { return m_headless ? TextureHandle{} : m_swapchain; }
    void swapchainSize(u32& w, u32& h) const override {
        w = m_headless ? 0 : m_width;
        h = m_headless ? 0 : m_height;
    }
    SurfaceTransform surfaceTransform() const override { return SurfaceTransform::Identity; }
    CommandList* beginCommandList(QueueType queue) override;
    void submit(Span<CommandList* const> lists) override;
    void endFrame() override;
    void waitIdle() override;
    void resize(u32 width, u32 height) override;
    bool readbackSwapchain(Vector<u8>& out, u32& w, u32& h) override;
    bool readbackTexture(TextureHandle texture, Vector<u8>& out, u32& w, u32& h) override;

    // Dung boi command list
    Funcs gl;
    DeviceStats m_stats;
    SlotMap<BufferRes, BufferTag> m_buffers;
    SlotMap<TextureRes, TextureTag> m_textures;
    SlotMap<SamplerRes, SamplerTag> m_samplers;
    SlotMap<ShaderRes, ShaderTag> m_shaders;
    SlotMap<PipelineRes, PipelineTag> m_pipelines;
    SlotMap<LayoutRes, BindGroupLayoutTag> m_layouts;
    SlotMap<GroupRes, BindGroupTag> m_groups;
    Vector<ProgramRes> m_programs;
    Vector<FboEntry> m_fbos;
    u64 m_frameIndex = 0;
    u32 m_width = 0, m_height = 0;
    bool m_anisotropy = false;
    f32 m_maxAnisotropy = 1.0f;
    GLuint getFramebuffer(const FboKey& key);
    void invalidateFramebuffers(GLuint texOrRb, bool renderbuffer);
    bool hasDebug() const { return gl.pushDebugGroup != nullptr; }

private:
    bool createContext(const DeviceDesc& desc);
    void destroyContext();
    void swapBuffers();
    void querySurfaceSize();
    bool linkProgram(ProgramRes& p, GLuint vs, GLuint fs);
    void releaseProgram(u32 index);
    bool readPixelsFromFbo(GLuint fbo, u32 w, u32 h, bool flip, Vector<u8>& out);

    DeviceCaps m_caps;
    Gles3CommandList m_cmd;
    TextureHandle m_swapchain;
    bool m_headless = false;
    bool m_frameOpen = false;
    bool m_vsync = true;
    GLuint m_vao = 0;
    GLuint m_readFbo = 0;
    // Host GL (desktop SDL): callback; Android: EGL tu quan ly.
    void (*m_hostSwap)(void*) = nullptr;
    void* m_hostUser = nullptr;
#ifdef TE_PLATFORM_ANDROID
    void* m_egl[3] = {nullptr, nullptr, nullptr}; // display, surface, context
    void* m_eglLib = nullptr;                     // dlopen libGLESv3 (fallback dlsym)
#endif
};

// Dich format
struct GlFormat {
    GLenum internalFormat = 0, format = 0, type = 0;
    bool compressed = false;
    u32 blockBytes = 4; // byte/pixel (khong nen) hoac byte/block 4x4..8x8 (nen)
    u32 blockW = 1, blockH = 1;
};
GlFormat toGlFormat(Format f);
u64 textureBytes(const TextureDesc& d);
const char* errorName(GLenum e);
void checkErrors(const Funcs& gl, const char* where);

} // namespace te::rhi::gl
