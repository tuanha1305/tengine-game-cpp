#pragma once
// Backend Metal (macOS + iOS). Phase 0: CAMetalLayer swapchain, render pass explicit (load/store, memoryless),
// pipeline + depth state, bind group -> slot Metal theo bang binding trong blob MSL (te/rhi/shader_blob.h),
// 2-3 frame in flight bang semaphore. Metal tu giu tham chieu resource dang dung trong command buffer
// nen khong can hang doi xoa tre; ARC quan ly vong doi object.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <TargetConditionals.h>
#include <dispatch/dispatch.h>

#include <te/core/assert.h>
#include <te/core/containers/slot_map.h>
#include <te/core/containers/vector.h>
#include <te/core/log.h>
#include <te/core/memory/allocator.h>
#include <te/rhi/rhi.h>
#include <te/rhi/shader_blob.h>

#include <cstdio>
#include <cstring>

namespace te::rhi::mtl {

constexpr u32 kMaxFramesInFlight = 3;
constexpr u32 kMaxBindGroups = 4;
constexpr u32 kMaxBindings = 16; // binding index toi da trong 1 set
constexpr u32 kMaxColorAttachments = 4;
constexpr u8 kNoSlot = 0xFF;

enum StageIndex : u32 { kStageVertex = 0, kStageFragment = 1, kStageCompute = 2, kStageCount = 3 };

// ---------------------------------------------------------------------------
// Resource structs
// ---------------------------------------------------------------------------
struct BufferRes {
    id<MTLBuffer> buffer = nil;
    u64 size = 0;
    MemoryUsage memory = MemoryUsage::GpuOnly;
};
struct TextureRes {
    id<MTLTexture> texture = nil;
    TextureDesc desc;
    MTLPixelFormat format = MTLPixelFormatInvalid;
    u64 bytes = 0;
    bool swapchain = false;
};
struct SamplerRes {
    id<MTLSamplerState> sampler = nil;
};
struct ShaderRes {
    id<MTLFunction> function = nil;
    ShaderStage stage = ShaderStage::Vertex;
    Vector<MslBinding> bindings;
    u32 workgroup[3] = {1, 1, 1};
    ShaderRes() : bindings(systemAllocator(), MemTag::Rhi) {}
};
struct LayoutRes {
    Vector<BindGroupLayoutEntry> entries;
    u32 dynamicCount = 0;
    LayoutRes() : entries(systemAllocator(), MemTag::Rhi) {}
};
struct GroupEntry {
    BindGroupEntry entry;
    BindingType type = BindingType::UniformBuffer;
    u32 dynamicIndex = 0; // thu tu trong dynamicOffsets (theo binding tang dan, giong Vulkan)
};
struct GroupRes {
    Vector<GroupEntry> entries;
    u32 dynamicCount = 0;
    GroupRes() : entries(systemAllocator(), MemTag::Rhi) {}
};
// Bang slot cua 1 stage: [set][binding] -> index [[buffer/texture/sampler(n)]], kNoSlot neu shader khong dung.
struct StageSlots {
    u8 buffer[kMaxBindGroups][kMaxBindings];
    u8 texture[kMaxBindGroups][kMaxBindings];
    u8 sampler[kMaxBindGroups][kMaxBindings];
    void reset() noexcept { std::memset(static_cast<void*>(this), 0xFF, sizeof(*this)); }
};
struct PipelineRes {
    id<MTLRenderPipelineState> render = nil;
    id<MTLComputePipelineState> compute = nil;
    id<MTLDepthStencilState> depthStencil = nil;
    StageSlots slots[kStageCount];
    MTLCullMode cull = MTLCullModeNone;
    MTLWinding winding = MTLWindingCounterClockwise;
    MTLPrimitiveType primitive = MTLPrimitiveTypeTriangle;
    MTLSize workgroup = {1, 1, 1};
    bool isCompute = false;
    PipelineRes() {
        for (StageSlots& s : slots) {
            s.reset();
        }
    }
};

class MetalDevice;

// ---------------------------------------------------------------------------
// CommandList
// ---------------------------------------------------------------------------
class MetalCommandList final : public CommandList {
public:
    explicit MetalCommandList(MetalDevice& dev) : m_dev(dev) {}

    void begin(id<MTLCommandBuffer> cb);
    void end(); // ket thuc moi encoder dang mo
    id<MTLCommandBuffer> handle() const noexcept { return m_cb; }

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

private:
    void endEncoders();
    id<MTLBlitCommandEncoder> blitEncoder();
    id<MTLComputeCommandEncoder> computeEncoder();
    void bindBuffer(u32 stage, u8 slot, id<MTLBuffer> buf, u64 offset);
    void bindTexture(u32 stage, u8 slot, id<MTLTexture> tex);
    void bindSampler(u32 stage, u8 slot, id<MTLSamplerState> s);

    MetalDevice& m_dev;
    id<MTLCommandBuffer> m_cb = nil;
    id<MTLRenderCommandEncoder> m_render = nil;
    id<MTLBlitCommandEncoder> m_blit = nil;
    id<MTLComputeCommandEncoder> m_compute = nil;
    PipelineRes* m_pso = nullptr;
    id<MTLBuffer> m_indexBuffer = nil;
    MTLIndexType m_indexType = MTLIndexTypeUInt16;
    u64 m_indexOffset = 0;
    u32 m_indexSize = 2;
    u32 m_passWidth = 0, m_passHeight = 0;
    bool m_inPass = false;
};

// ---------------------------------------------------------------------------
// Device
// ---------------------------------------------------------------------------
class MetalDevice final : public Device {
public:
    friend class MetalCommandList;

    MetalDevice();
    ~MetalDevice() override;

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
    TextureHandle swapchainTexture() override;
    void swapchainSize(u32& outWidth, u32& outHeight) const override {
        outWidth = headless() ? 0u : m_width;
        outHeight = headless() ? 0u : m_height;
    }
    SurfaceTransform surfaceTransform() const override { return SurfaceTransform::Identity; }
    CommandList* beginCommandList(QueueType queue) override;
    void submit(Span<CommandList* const> lists) override;
    void endFrame() override;
    void waitIdle() override;
    void resize(u32 width, u32 height) override;
    bool readbackSwapchain(Vector<u8>& outRgba8, u32& outWidth, u32& outHeight) override;
    bool readbackTexture(TextureHandle texture, Vector<u8>& outRgba8, u32& outWidth, u32& outHeight) override;

private:
    bool headless() const noexcept { return m_layer == nil; }
    void commitPending(); // commit moi command buffer da submit() (theo thu tu)
    bool readbackMtl(id<MTLTexture> tex, MTLPixelFormat format, Vector<u8>& out, u32& w, u32& h);
    MTLPixelFormat pixelFormat(Format f) const;
    bool fillSlots(PipelineRes& p, u32 stage, const ShaderRes& s, const char* debugName);

    DeviceCaps m_caps;
    DeviceStats m_stats;
    id<MTLDevice> m_device = nil;
    id<MTLCommandQueue> m_queue = nil;
    CAMetalLayer* m_layer = nil;
    id<CAMetalDrawable> m_drawable = nil;
    TextureHandle m_swapchainTex;
    dispatch_semaphore_t m_frameSem = nullptr;
    bool m_appleGpu = false;  // TBDR: memoryless, framebuffer fetch, ASTC/ETC2
    bool m_depth24 = false;   // Depth24Unorm_Stencil8 (macOS Intel/AMD)
    u32 m_width = 0, m_height = 0;
    bool m_vsync = true;

    SlotMap<BufferRes, BufferTag> m_buffers;
    SlotMap<TextureRes, TextureTag> m_textures;
    SlotMap<SamplerRes, SamplerTag> m_samplers;
    SlotMap<ShaderRes, ShaderTag> m_shaders;
    SlotMap<PipelineRes, PipelineTag> m_pipelines;
    SlotMap<LayoutRes, BindGroupLayoutTag> m_layouts;
    SlotMap<GroupRes, BindGroupTag> m_groups;

    Vector<MetalCommandList*> m_lists; // pool tai su dung
    u32 m_used = 0;
    Vector<MetalCommandList*> m_pending; // da submit(), chua commit
    u32 m_framesInFlight = 2;
    u64 m_frameIndex = 0;
    bool m_frameOpen = false;
};

// ---------------------------------------------------------------------------
// Enum mapping (metal_utils.mm)
// ---------------------------------------------------------------------------
MTLPixelFormat toMtl(Format f, bool depth24Supported);
MTLVertexFormat toMtlVertex(Format f);
MTLLoadAction toMtl(LoadOp op);
MTLStoreAction toMtl(StoreOp op);
MTLPrimitiveType toMtl(PrimitiveTopology t);
MTLCullMode toMtl(CullMode c);
MTLWinding toMtl(FrontFace f);
MTLCompareFunction toMtl(CompareOp c);
MTLBlendFactor toMtl(BlendFactor f);
MTLBlendOperation toMtl(BlendOp o);
MTLSamplerMinMagFilter toMtl(Filter f);
MTLSamplerMipFilter toMtlMip(Filter f);
MTLSamplerAddressMode toMtl(AddressMode m);
MTLColorWriteMask toMtlWriteMask(u8 mask);
bool formatHasStencil(Format f);
// Kich thuoc block (bw x bh pixel) va so byte moi block. Format khong nen: 1x1.
void formatBlockInfo(Format f, u32& blockW, u32& blockH, u32& blockBytes);
u64 estimateTextureBytes(const TextureDesc& d);
NSString* nsString(const char* s);

} // namespace te::rhi::mtl
