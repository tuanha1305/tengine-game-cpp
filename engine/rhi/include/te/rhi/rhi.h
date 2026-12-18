#pragma once
// RHI: API kieu WebGPU/Metal, explicit render pass (load/store, memoryless) cho GPU tile-based.
// Day la skeleton interface (docs/02 §4.3); backend Vulkan/Metal/GLES3 implement o Phase 0.
#include <te/core/containers/span.h>
#include <te/core/containers/vector.h>
#include <te/core/handle.h>
#include <te/core/math/mat.h>
#include <te/core/types.h>

namespace te::rhi {

// ---------------------------------------------------------------------------
// Handles
// ---------------------------------------------------------------------------
struct BufferTag {};
struct TextureTag {};
struct SamplerTag {};
struct ShaderTag {};
struct PipelineTag {};
struct BindGroupLayoutTag {};
struct BindGroupTag {};
using BufferHandle = Handle<BufferTag>;
using TextureHandle = Handle<TextureTag>;
using SamplerHandle = Handle<SamplerTag>;
using ShaderHandle = Handle<ShaderTag>;
using PipelineHandle = Handle<PipelineTag>;
using BindGroupLayoutHandle = Handle<BindGroupLayoutTag>;
using BindGroupHandle = Handle<BindGroupTag>;

// ---------------------------------------------------------------------------
// Enums
// ---------------------------------------------------------------------------
enum class Backend : u8 { Null, Vulkan, Metal, Gles3 };
TE_API const char* backendName(Backend b);

enum class Format : u8 {
    Undefined = 0,
    // color
    R8_UNORM,
    RG8_UNORM,
    RGBA8_UNORM,
    RGBA8_SRGB,
    BGRA8_UNORM,
    BGRA8_SRGB,
    R16_FLOAT,
    RG16_FLOAT,
    RGBA16_FLOAT,
    R32_FLOAT,
    RG32_FLOAT,
    RGB32_FLOAT,
    RGBA32_FLOAT,
    // vertex-only (quantized)
    RG16_SNORM,
    RGBA16_SNORM,
    RGBA8_SNORM,
    RGBA8_UINT,
    RG16_FLOAT_VERTEX,
    R11G11B10_FLOAT,
    RGB10A2_UNORM,
    // depth/stencil
    D16_UNORM,
    D24_UNORM_S8_UINT,
    D32_FLOAT,
    D32_FLOAT_S8_UINT,
    // compressed (mobile)
    ETC2_RGB8_UNORM,
    ETC2_RGB8_SRGB,
    ETC2_RGBA8_UNORM,
    ETC2_RGBA8_SRGB,
    EAC_R11_UNORM,
    EAC_RG11_UNORM,
    ASTC_4x4_UNORM,
    ASTC_4x4_SRGB,
    ASTC_6x6_UNORM,
    ASTC_6x6_SRGB,
    ASTC_8x8_UNORM,
    ASTC_8x8_SRGB,
    // desktop fallback
    BC1_RGBA_UNORM,
    BC3_RGBA_UNORM,
    BC7_RGBA_UNORM,
    Count
};
TE_API bool isDepthFormat(Format f);
TE_API bool isCompressedFormat(Format f);
TE_API bool isSrgbFormat(Format f);
// Kich thuoc block (1x1 voi format thuong) va so byte moi block. Byte 1 mip = ceil(w/bw)*ceil(h/bh)*bytes.
TE_API void formatBlockInfo(Format f, u32& blockW, u32& blockH, u32& blockBytes);
TE_API u64 formatMipBytes(Format f, u32 width, u32 height);
struct DeviceCaps;
// Format nen co dung duoc tren device nay khong (ASTC/ETC2/BC theo caps). Format thuong: luon true.
TE_API bool deviceSupportsFormat(const DeviceCaps& caps, Format f);

enum class BufferUsage : u16 {
    None = 0,
    Vertex = 1 << 0,
    Index = 1 << 1,
    Uniform = 1 << 2,
    Storage = 1 << 3,
    Indirect = 1 << 4,
    TransferSrc = 1 << 5,
    TransferDst = 1 << 6,
};
enum class TextureUsage : u16 {
    None = 0,
    Sampled = 1 << 0,
    Storage = 1 << 1,
    RenderTarget = 1 << 2,
    DepthStencil = 1 << 3,
    TransferSrc = 1 << 4,
    TransferDst = 1 << 5,
    InputAttachment = 1 << 6, // subpass input / framebuffer fetch
    Transient = 1 << 7,       // RenderGraph duoc alias; memoryless neu backend ho tro
};
constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) noexcept {
    return static_cast<BufferUsage>(static_cast<u16>(a) | static_cast<u16>(b));
}
constexpr bool has(BufferUsage a, BufferUsage b) noexcept { return (static_cast<u16>(a) & static_cast<u16>(b)) != 0; }
constexpr TextureUsage operator|(TextureUsage a, TextureUsage b) noexcept {
    return static_cast<TextureUsage>(static_cast<u16>(a) | static_cast<u16>(b));
}
constexpr bool has(TextureUsage a, TextureUsage b) noexcept {
    return (static_cast<u16>(a) & static_cast<u16>(b)) != 0;
}

enum class MemoryUsage : u8 { GpuOnly, CpuToGpu, GpuToCpu };
enum class TextureType : u8 { Tex2D, Tex2DArray, TexCube, Tex3D };
enum class LoadOp : u8 { Load, Clear, DontCare };
enum class StoreOp : u8 { Store, DontCare };
enum class PrimitiveTopology : u8 { TriangleList, TriangleStrip, LineList, PointList };
enum class CullMode : u8 { None, Front, Back };
enum class FrontFace : u8 { CCW, CW };
enum class CompareOp : u8 { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
enum class BlendFactor : u8 { Zero, One, SrcAlpha, OneMinusSrcAlpha, DstAlpha, OneMinusDstAlpha, SrcColor, DstColor };
enum class BlendOp : u8 { Add, Subtract, ReverseSubtract, Min, Max };
enum class Filter : u8 { Nearest, Linear };
enum class AddressMode : u8 { Repeat, MirrorRepeat, ClampToEdge };
enum class ShaderStage : u8 { Vertex, Fragment, Compute };
enum class IndexFormat : u8 { U16, U32 };
enum class QueueType : u8 { Graphics, Compute, Transfer };
enum class BindingType : u8 { UniformBuffer, UniformBufferDynamic, StorageBuffer, SampledTexture, Sampler, InputAttachment };
// Pre-rotation (Android): swapchain image nam theo huong tu nhien cua man hinh, app xoay clip space.
enum class SurfaceTransform : u8 { Identity, Rotate90, Rotate180, Rotate270 };
// Ma tran xoay clip space cho pre-rotation: viewProj = surfaceRotationMatrix(dev->surfaceTransform()) * proj * view.
// Theo Vulkan, ROTATE_90 = noi dung xoay 90 do THEO CHIEU KIM DONG HO truoc khi present (clip Y-up: (x,y) -> (y,-x)).
inline float4x4 surfaceRotationMatrix(SurfaceTransform t) noexcept {
    switch (t) {
    case SurfaceTransform::Rotate90: // (x, y) -> (y, -x)
        return float4x4{{0, -1, 0, 0}, {1, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    case SurfaceTransform::Rotate180: // (x, y) -> (-x, -y)
        return float4x4{{-1, 0, 0, 0}, {0, -1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    case SurfaceTransform::Rotate270: // (x, y) -> (-y, x)
        return float4x4{{0, 1, 0, 0}, {-1, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    default: return float4x4::identity();
    }
}

// ---------------------------------------------------------------------------
// Descs
// ---------------------------------------------------------------------------
struct BufferDesc {
    u64 size = 0;
    BufferUsage usage = BufferUsage::None;
    MemoryUsage memory = MemoryUsage::GpuOnly;
    const char* debugName = nullptr;
};

struct TextureDesc {
    TextureType type = TextureType::Tex2D;
    Format format = Format::RGBA8_UNORM;
    u32 width = 1, height = 1, depth = 1;
    u32 mipLevels = 1;
    u32 arrayLayers = 1;
    u32 sampleCount = 1; // MSAA
    TextureUsage usage = TextureUsage::Sampled;
    const char* debugName = nullptr;
};

struct SamplerDesc {
    Filter minFilter = Filter::Linear, magFilter = Filter::Linear, mipFilter = Filter::Linear;
    AddressMode addressU = AddressMode::Repeat, addressV = AddressMode::Repeat, addressW = AddressMode::Repeat;
    f32 maxAnisotropy = 1.0f;
    f32 mipLodBias = 0.0f;
    bool compareEnable = false; // shadow sampler
    CompareOp compareOp = CompareOp::LessEqual;
};

struct ShaderDesc {
    ShaderStage stage = ShaderStage::Vertex;
    Span<const u8> bytecode; // SPIR-V (Vulkan) / MSL blob (Metal) / GLSL ES 3.00 NUL-terminated (GLES3, te_spv2glsl)
    const char* entryPoint = "main";
    const char* debugName = nullptr;
};

struct VertexAttribute {
    u32 location = 0;
    u32 binding = 0;
    Format format = Format::RGB32_FLOAT;
    u32 offset = 0;
};
struct VertexBinding {
    u32 stride = 0;
    bool perInstance = false;
};

// Layout lenh drawIndexedIndirect trong buffer (khop VkDrawIndexedIndirectCommand / Metal MTLDrawIndexedPrimitivesIndirectArguments).
struct DrawIndexedIndirectArgs {
    u32 indexCount = 0;
    u32 instanceCount = 1;
    u32 firstIndex = 0;
    i32 vertexOffset = 0;
    u32 firstInstance = 0;
};

struct BindGroupLayoutEntry {
    u32 binding = 0;
    BindingType type = BindingType::UniformBuffer;
    u32 count = 1;
    u8 stages = 0; // bitmask ShaderStage
};
struct BindGroupLayoutDesc {
    Span<const BindGroupLayoutEntry> entries;
    const char* debugName = nullptr;
};

struct BindGroupEntry {
    u32 binding = 0;
    BufferHandle buffer;
    u64 bufferOffset = 0, bufferRange = 0;
    TextureHandle texture;
    SamplerHandle sampler;
};
struct BindGroupDesc {
    BindGroupLayoutHandle layout;
    Span<const BindGroupEntry> entries;
    const char* debugName = nullptr;
};

struct ColorTargetState {
    Format format = Format::BGRA8_UNORM;
    bool blendEnable = false;
    BlendFactor srcColor = BlendFactor::SrcAlpha, dstColor = BlendFactor::OneMinusSrcAlpha;
    BlendFactor srcAlpha = BlendFactor::One, dstAlpha = BlendFactor::OneMinusSrcAlpha;
    BlendOp colorOp = BlendOp::Add, alphaOp = BlendOp::Add;
    u8 writeMask = 0xF;
};
struct DepthStencilState {
    Format format = Format::Undefined;
    bool depthTest = true, depthWrite = true;
    CompareOp depthCompare = CompareOp::GreaterEqual; // reverse-Z mac dinh
};
struct RenderPipelineDesc {
    ShaderHandle vertex, fragment;
    Span<const VertexBinding> vertexBindings;
    Span<const VertexAttribute> vertexAttributes;
    Span<const BindGroupLayoutHandle> bindGroupLayouts; // toi da 4 set (docs/02 §4.3)
    Span<const ColorTargetState> colorTargets;
    DepthStencilState depthStencil;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    CullMode cullMode = CullMode::Back;
    FrontFace frontFace = FrontFace::CCW;
    u32 sampleCount = 1;
    bool alphaToCoverage = false; // MSAA: alpha -> coverage mask (alpha test mem, khong rang cua); sampleCount > 1
    u32 subpassIndex = 0;
    const char* debugName = nullptr;
};
struct ComputePipelineDesc {
    ShaderHandle compute;
    Span<const BindGroupLayoutHandle> bindGroupLayouts;
    const char* debugName = nullptr;
};

struct ClearValue {
    f32 color[4] = {0, 0, 0, 1};
    f32 depth = 0.0f; // reverse-Z: clear 0
    u32 stencil = 0;
};
struct ColorAttachment {
    TextureHandle texture;
    TextureHandle resolveTexture; // MSAA resolve trong tile
    LoadOp load = LoadOp::Clear;
    StoreOp store = StoreOp::Store;
    ClearValue clear;
    u32 mipLevel = 0, arrayLayer = 0;
};
struct DepthAttachment {
    TextureHandle texture;
    LoadOp load = LoadOp::Clear;
    StoreOp store = StoreOp::DontCare; // depth thuong khong can store tren TBDR
    ClearValue clear;
};
struct RenderPassDesc {
    Span<const ColorAttachment> colors;
    DepthAttachment depth;
    u32 width = 0, height = 0;
    const char* debugName = nullptr;
};

struct DeviceCaps {
    Backend backend = Backend::Null;
    bool compute = false;
    bool subpassInput = false;      // Vulkan subpass / Metal tile / GLES framebuffer fetch
    bool memorylessAttachment = false;
    bool indirectDraw = false;          // multi-draw indirect (1 lenh nhieu draw); khong co thi backend lap tung draw
    bool indirectFirstInstance = false; // firstInstance != 0 trong lenh indirect (Vulkan drawIndirectFirstInstance)
    bool astc = false, etc2 = false, bc = false;
    bool textureArray = true;
    u32 maxTextureSize = 4096;
    u32 maxSampleCount = 1; // MSAA toi da cho color + depth attachment (1/2/4/8)
    u32 maxUniformBufferRange = 16384;
    u32 maxBoundBindGroups = 4;
    u32 uniformBufferAlignment = 256;
    Format swapchainFormat = Format::BGRA8_UNORM; // format that cua swapchain (pipeline phai khop)
    bool framePacing = false; // frame pacing dang hoat dong (Android Swappy); setTargetFrameNs() co tac dung
    char gpuName[128] = "null";
    char driverInfo[128] = "";
};

// Tao surface tu window cua host (vd SDL_Vulkan_CreateSurface). instance = VkInstance, outSurface = VkSurfaceKHR*.
using SurfaceCreateFn = bool (*)(void* instance, void* user, void* outSurface);

struct DeviceDesc {
    Backend backend = Backend::Null;
    // Android: ANativeWindow*; iOS/macOS Metal: CAMetalLayer*. Desktop Vulkan dung createSurface.
    // Khong co ca hai -> device headless (khong swapchain; ve offscreen + readbackTexture, dung cho test/CI).
    void* nativeWindow = nullptr;
    SurfaceCreateFn createSurface = nullptr;
    void* createSurfaceUser = nullptr;
    const char* const* instanceExtensions = nullptr; // extension host yeu cau (VK_KHR_win32_surface, ...)
    u32 instanceExtensionCount = 0;
    u32 width = 0, height = 0;
    bool enableValidation = false;
    bool vsync = true;
    u32 framesInFlight = 2;
    // Android: pre-rotation (preTransform = currentTransform, khong ton pass xoay cua compositor). App phai nhan
    // surfaceRotationMatrix() vao projection va tao render target theo swapchainSize(). Tat -> IDENTITY, compositor xoay.
    bool preRotate = true;
    // File pipeline cache (Vulkan VkPipelineCache; Metal: binary archive sau). nullptr = khong luu.
    const char* pipelineCachePath = nullptr;
    // Android frame pacing (AGDK Swappy): can vsync = true, JNIEnv* cua thread goi va jobject GameActivity
    // (AndroidHost::jniEnv()/javaActivity()). targetFrameNs = 0 -> theo chu ky man hinh; 33333333 = 30 fps.
    bool framePacing = true;
    u64 targetFrameNs = 0;
    void* androidJniEnv = nullptr;
    void* androidActivity = nullptr;
    // GLES3 tren desktop: host (SDL) tao context ES 3.0 + make current roi cung cap loader/swap. Android: de trong,
    // backend tu tao EGL tu nativeWindow (nullptr -> pbuffer headless). glSwapBuffers == nullptr -> headless.
    void* (*glGetProcAddress)(const char* name) = nullptr;
    void (*glSwapBuffers)(void* user) = nullptr;
    void (*glSetSwapInterval)(void* user, int interval) = nullptr;
    void* glHostUser = nullptr;
};

// Moc thoi gian GPU: CommandList::writeTimestamp(i) ghi dong ho GPU (sau khi moi lenh truoc do xong) vao o i;
// Device::gpuTimestamps() tra ket qua (ns) cua frame GAN NHAT DA HOAN TAT (tre framesInFlight frame), o chua ghi = 0.
// Chi dang tin o ranh gioi pass tren GPU tile-based (trong pass, tile chay xen ke).
inline constexpr u32 kMaxGpuTimestamps = 16;

struct DeviceStats {
    u32 buffers = 0, textures = 0, samplers = 0, shaders = 0, pipelines = 0, bindGroups = 0;
    u64 bufferBytes = 0, textureBytes = 0;
    u32 drawCalls = 0, dispatches = 0, renderPasses = 0; // reset moi frame
};

// ---------------------------------------------------------------------------
// CommandList & Device
// ---------------------------------------------------------------------------
class CommandList {
public:
    virtual ~CommandList() = default;
    virtual void beginRenderPass(const RenderPassDesc& desc) = 0;
    virtual void nextSubpass() = 0;
    virtual void endRenderPass() = 0;
    virtual void setViewport(f32 x, f32 y, f32 w, f32 h, f32 minDepth = 0.0f, f32 maxDepth = 1.0f) = 0;
    virtual void setScissor(i32 x, i32 y, u32 w, u32 h) = 0;
    virtual void setPipeline(PipelineHandle pipeline) = 0;
    virtual void setBindGroup(u32 set, BindGroupHandle group, Span<const u32> dynamicOffsets = {}) = 0;
    virtual void setVertexBuffer(u32 slot, BufferHandle buffer, u64 offset = 0) = 0;
    virtual void setIndexBuffer(BufferHandle buffer, IndexFormat format, u64 offset = 0) = 0;
    virtual void draw(u32 vertexCount, u32 instanceCount = 1, u32 firstVertex = 0, u32 firstInstance = 0) = 0;
    virtual void drawIndexed(u32 indexCount, u32 instanceCount = 1, u32 firstIndex = 0, i32 vertexOffset = 0,
                             u32 firstInstance = 0) = 0;
    virtual void drawIndexedIndirect(BufferHandle args, u64 offset, u32 drawCount, u32 stride) = 0;
    virtual void dispatch(u32 x, u32 y, u32 z) = 0;
    virtual void copyBuffer(BufferHandle src, u64 srcOffset, BufferHandle dst, u64 dstOffset, u64 size) = 0;
    virtual void copyBufferToTexture(BufferHandle src, u64 srcOffset, TextureHandle dst, u32 mip, u32 layer) = 0;
    virtual void pushDebugGroup(const char* name) = 0;
    virtual void popDebugGroup() = 0;
    virtual void writeTimestamp(u32 index) { (void)index; } // index < kMaxGpuTimestamps; backend khong ho tro: bo qua
};

class Device {
public:
    virtual ~Device() = default;
    virtual const DeviceCaps& caps() const = 0;
    virtual const DeviceStats& stats() const = 0;

    virtual BufferHandle createBuffer(const BufferDesc& desc, Span<const u8> initialData = {}) = 0;
    virtual TextureHandle createTexture(const TextureDesc& desc) = 0;
    virtual SamplerHandle createSampler(const SamplerDesc& desc) = 0;
    virtual ShaderHandle createShader(const ShaderDesc& desc) = 0;
    virtual PipelineHandle createRenderPipeline(const RenderPipelineDesc& desc) = 0;
    virtual PipelineHandle createComputePipeline(const ComputePipelineDesc& desc) = 0;
    virtual BindGroupLayoutHandle createBindGroupLayout(const BindGroupLayoutDesc& desc) = 0;
    virtual BindGroupHandle createBindGroup(const BindGroupDesc& desc) = 0;

    virtual void destroyBuffer(BufferHandle h) = 0;
    virtual void destroyTexture(TextureHandle h) = 0;
    virtual void destroySampler(SamplerHandle h) = 0;
    virtual void destroyShader(ShaderHandle h) = 0;
    virtual void destroyPipeline(PipelineHandle h) = 0;
    virtual void destroyBindGroupLayout(BindGroupLayoutHandle h) = 0;
    virtual void destroyBindGroup(BindGroupHandle h) = 0;

    // Map/unmap cho buffer CpuToGpu (staging ring).
    virtual void* mapBuffer(BufferHandle h) = 0;
    virtual void unmapBuffer(BufferHandle h) = 0;

    // Frame
    virtual bool beginFrame() = 0; // false = surface lost / minimized
    virtual TextureHandle swapchainTexture() = 0;
    // Kich thuoc that cua swapchain image (sau pre-rotation co the la (H, W) cua cua so). 0x0 neu headless.
    // Depth/render target di kem swapchain phai tao theo kich thuoc nay.
    virtual void swapchainSize(u32& outWidth, u32& outHeight) const = 0;
    // Xoay hien tai cua swapchain (chi Vulkan Android khac Identity). Viewport/scissor do backend tu xoay; app chi
    // can nhan surfaceRotationMatrix() vao projection.
    virtual SurfaceTransform surfaceTransform() const = 0;
    virtual CommandList* beginCommandList(QueueType queue = QueueType::Graphics) = 0;
    virtual void submit(Span<CommandList* const> lists) = 0;
    virtual void endFrame() = 0; // present
    virtual void waitIdle() = 0;
    // Ket qua writeTimestamp cua frame gan nhat da xong: outNs[i] = thoi diem (ns, dong ho GPU), 0 = khong ghi/khong san.
    // Tra ve so o hop le (0 = backend khong ho tro hoac chua co frame nao xong).
    virtual u32 gpuTimestamps(Span<u64> outNs) { (void)outNs; return 0; }
    virtual void resize(u32 width, u32 height) = 0;
    // Frame pacing: doi khoang cach frame muc tieu (ns, boi so chu ky man hinh; 0 = chu ky man hinh).
    // Khong co pacing (caps.framePacing = false) -> bo qua.
    virtual void setTargetFrameNs(u64) {}
    // Chu ky lam tuoi man hinh (ns) do frame pacing bao; 0 neu khong biet.
    virtual u64 refreshPeriodNs() const { return 0; }

    // Debug/test: doc swapchain image cua frame hien tai ve CPU (RGBA8, tightly packed, hang tren truoc).
    // Goi sau submit() va truoc endFrame(). Dung GPU (stall) -> chi dung cho screenshot/golden test.
    virtual bool readbackSwapchain(Vector<u8>& outRgba8, u32& outWidth, u32& outHeight) = 0;
    // Nhu tren cho texture 2D mau 8-bit (RGBA8/BGRA8, mip 0, layer 0). Goi giua beginFrame/endFrame sau submit()
    // cua cac lenh ve vao texture do.
    virtual bool readbackTexture(TextureHandle texture, Vector<u8>& outRgba8, u32& outWidth, u32& outHeight) = 0;
};

TE_API Device* createDevice(const DeviceDesc& desc);
TE_API void destroyDevice(Device* device);
TE_API bool isBackendCompiled(Backend b);
// Backend GPU mac dinh cua build nay: Metal (Apple) > Vulkan > GLES3 > Null.
TE_API Backend defaultBackend();

} // namespace te::rhi
