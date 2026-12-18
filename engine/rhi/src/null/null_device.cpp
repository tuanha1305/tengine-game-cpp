// Null backend: khong GPU. Theo doi handle & thong ke de chay unit test / headless / CI.
#include <te/core/assert.h>
#include <te/core/containers/slot_map.h>
#include <te/core/log.h>
#include <te/core/memory/allocator.h>
#include <te/rhi/rhi.h>

namespace te::rhi {
namespace {

u64 estimateTextureBytes(const TextureDesc& d) {
    // Uoc luong tho: 4 B/pixel khong nen, 1 B/pixel ASTC4x4/ETC2 RGBA, 0.44 B ASTC6x6, 0.25 ASTC8x8.
    f64 bpp = 4.0;
    switch (d.format) {
    case Format::ETC2_RGB8_UNORM: case Format::ETC2_RGB8_SRGB: case Format::EAC_R11_UNORM: bpp = 0.5; break;
    case Format::ETC2_RGBA8_UNORM: case Format::ETC2_RGBA8_SRGB: case Format::EAC_RG11_UNORM:
    case Format::ASTC_4x4_UNORM: case Format::ASTC_4x4_SRGB: case Format::BC3_RGBA_UNORM: case Format::BC7_RGBA_UNORM:
        bpp = 1.0; break;
    case Format::BC1_RGBA_UNORM: bpp = 0.5; break;
    case Format::ASTC_6x6_UNORM: case Format::ASTC_6x6_SRGB: bpp = 128.0 / 36.0 / 8.0; break;
    case Format::ASTC_8x8_UNORM: case Format::ASTC_8x8_SRGB: bpp = 0.25; break;
    case Format::R8_UNORM: bpp = 1.0; break;
    case Format::RG8_UNORM: case Format::R16_FLOAT: case Format::D16_UNORM: bpp = 2.0; break;
    case Format::RGBA16_FLOAT: case Format::RG32_FLOAT: bpp = 8.0; break;
    case Format::RGBA32_FLOAT: bpp = 16.0; break;
    case Format::D32_FLOAT_S8_UINT: bpp = 5.0; break;
    default: break;
    }
    u64 total = 0;
    u32 w = d.width, h = d.height, z = d.depth;
    for (u32 m = 0; m < d.mipLevels; ++m) {
        total += static_cast<u64>(static_cast<f64>(w) * static_cast<f64>(h) * static_cast<f64>(z) * bpp);
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        z = z > 1 ? z / 2 : 1;
    }
    return total * d.arrayLayers * d.sampleCount;
}

struct NullBuffer {
    BufferDesc desc;
    u8* cpu = nullptr; // CpuToGpu/GpuToCpu: bo nho that de test map/unmap
};
struct NullTexture {
    TextureDesc desc;
    u64 bytes = 0;
};
struct NullSampler {
    SamplerDesc desc;
};
struct NullShader {
    ShaderStage stage;
};
struct NullPipeline {
    bool compute = false;
};
struct NullBindGroupLayout {
    u32 entryCount = 0;
};
struct NullBindGroup {
    u32 entryCount = 0;
};

class NullCommandList final : public CommandList {
public:
    explicit NullCommandList(DeviceStats& stats) : m_stats(stats) {}
    void beginRenderPass(const RenderPassDesc&) override {
        TE_ASSERT(!m_inPass, "beginRenderPass long nhau");
        m_inPass = true;
        ++m_stats.renderPasses;
    }
    void nextSubpass() override { TE_ASSERT(m_inPass); }
    void endRenderPass() override {
        TE_ASSERT(m_inPass, "endRenderPass khi khong co pass");
        m_inPass = false;
    }
    void setViewport(f32, f32, f32, f32, f32, f32) override {}
    void setScissor(i32, i32, u32, u32) override {}
    void setPipeline(PipelineHandle p) override { m_pipeline = p; }
    void setBindGroup(u32 set, BindGroupHandle, Span<const u32>) override { TE_ASSERT(set < 4); }
    void setVertexBuffer(u32, BufferHandle, u64) override {}
    void setIndexBuffer(BufferHandle, IndexFormat, u64) override {}
    void draw(u32, u32, u32, u32) override { recordDraw(); }
    void drawIndexed(u32, u32, u32, i32, u32) override { recordDraw(); }
    void drawIndexedIndirect(BufferHandle, u64, u32 drawCount, u32) override {
        TE_ASSERT(m_inPass);
        m_stats.drawCalls += drawCount;
    }
    void dispatch(u32, u32, u32) override {
        TE_ASSERT(!m_inPass, "dispatch trong render pass");
        ++m_stats.dispatches;
    }
    void copyBuffer(BufferHandle, u64, BufferHandle, u64, u64) override {}
    void copyBufferToTexture(BufferHandle, u64, TextureHandle, u32, u32) override {}
    void pushDebugGroup(const char*) override {}
    void popDebugGroup() override {}

private:
    void recordDraw() {
        TE_ASSERT(m_inPass, "draw ngoai render pass");
        TE_ASSERT(m_pipeline.isValid(), "draw khi chua setPipeline");
        ++m_stats.drawCalls;
    }
    DeviceStats& m_stats;
    PipelineHandle m_pipeline;
    bool m_inPass = false;
};

class NullDevice final : public Device {
public:
    explicit NullDevice(const DeviceDesc& desc)
        : m_buffers(systemAllocator(), MemTag::Rhi), m_textures(systemAllocator(), MemTag::Rhi),
          m_samplers(systemAllocator(), MemTag::Rhi), m_shaders(systemAllocator(), MemTag::Rhi),
          m_pipelines(systemAllocator(), MemTag::Rhi), m_layouts(systemAllocator(), MemTag::Rhi),
          m_groups(systemAllocator(), MemTag::Rhi), m_cmd(m_stats) {
        m_caps.backend = Backend::Null;
        m_caps.compute = true;
        m_caps.subpassInput = true;
        m_caps.memorylessAttachment = true;
        m_caps.indirectDraw = true;
        m_caps.indirectFirstInstance = true;
        m_caps.astc = m_caps.etc2 = m_caps.bc = true;
        m_caps.maxSampleCount = 8;
        m_width = desc.width ? desc.width : 1280;
        m_height = desc.height ? desc.height : 720;
        TextureDesc sc;
        sc.width = m_width;
        sc.height = m_height;
        sc.format = Format::BGRA8_UNORM;
        sc.usage = TextureUsage::RenderTarget;
        sc.debugName = "swapchain";
        m_swapchain = createTexture(sc);
    }
    ~NullDevice() override {
        destroyTexture(m_swapchain);
        if (m_stats.buffers || m_stats.textures || m_stats.pipelines || m_stats.bindGroups || m_stats.shaders ||
            m_stats.samplers) {
            TE_LOG_WARN("rhi", "NullDevice: ro ri resource: buf=%u tex=%u smp=%u sh=%u pso=%u bg=%u",
                        m_stats.buffers, m_stats.textures, m_stats.samplers, m_stats.shaders, m_stats.pipelines,
                        m_stats.bindGroups);
        }
        m_buffers.forEach([](BufferHandle, NullBuffer& b) {
            if (b.cpu) {
                systemAllocator().free(b.cpu, b.desc.size, MemTag::Rhi);
            }
        });
    }

    const DeviceCaps& caps() const override { return m_caps; }
    const DeviceStats& stats() const override { return m_stats; }

    BufferHandle createBuffer(const BufferDesc& desc, Span<const u8> init) override {
        TE_ASSERT(desc.size > 0);
        NullBuffer b{desc, nullptr};
        if (desc.memory != MemoryUsage::GpuOnly || !init.empty()) {
            b.cpu = static_cast<u8*>(systemAllocator().alloc(desc.size, 16, MemTag::Rhi));
            if (!init.empty()) {
                TE_ASSERT(init.size() <= desc.size);
                for (usize i = 0; i < init.size(); ++i) {
                    b.cpu[i] = init[i];
                }
            }
        }
        ++m_stats.buffers;
        m_stats.bufferBytes += desc.size;
        return m_buffers.insert(b);
    }
    TextureHandle createTexture(const TextureDesc& desc) override {
        TE_ASSERT(desc.width > 0 && desc.height > 0 && desc.mipLevels > 0);
        NullTexture t{desc, estimateTextureBytes(desc)};
        ++m_stats.textures;
        m_stats.textureBytes += t.bytes;
        return m_textures.insert(t);
    }
    SamplerHandle createSampler(const SamplerDesc& desc) override {
        ++m_stats.samplers;
        return m_samplers.insert(NullSampler{desc});
    }
    ShaderHandle createShader(const ShaderDesc& desc) override {
        ++m_stats.shaders;
        return m_shaders.insert(NullShader{desc.stage});
    }
    PipelineHandle createRenderPipeline(const RenderPipelineDesc& desc) override {
        TE_ASSERT(desc.vertex.isValid(), "render pipeline can vertex shader");
        TE_ASSERT(desc.bindGroupLayouts.size() <= m_caps.maxBoundBindGroups);
        ++m_stats.pipelines;
        return m_pipelines.insert(NullPipeline{false});
    }
    PipelineHandle createComputePipeline(const ComputePipelineDesc& desc) override {
        TE_ASSERT(desc.compute.isValid());
        ++m_stats.pipelines;
        return m_pipelines.insert(NullPipeline{true});
    }
    BindGroupLayoutHandle createBindGroupLayout(const BindGroupLayoutDesc& desc) override {
        return m_layouts.insert(NullBindGroupLayout{static_cast<u32>(desc.entries.size())});
    }
    BindGroupHandle createBindGroup(const BindGroupDesc& desc) override {
        TE_ASSERT(m_layouts.contains(desc.layout), "bind group layout khong hop le");
        ++m_stats.bindGroups;
        return m_groups.insert(NullBindGroup{static_cast<u32>(desc.entries.size())});
    }

    void destroyBuffer(BufferHandle h) override {
        if (NullBuffer* b = m_buffers.get(h)) {
            if (b->cpu) {
                systemAllocator().free(b->cpu, b->desc.size, MemTag::Rhi);
            }
            m_stats.bufferBytes -= b->desc.size;
            --m_stats.buffers;
            m_buffers.erase(h);
        }
    }
    void destroyTexture(TextureHandle h) override {
        if (NullTexture* t = m_textures.get(h)) {
            m_stats.textureBytes -= t->bytes;
            --m_stats.textures;
            m_textures.erase(h);
        }
    }
    void destroySampler(SamplerHandle h) override {
        if (m_samplers.erase(h)) {
            --m_stats.samplers;
        }
    }
    void destroyShader(ShaderHandle h) override {
        if (m_shaders.erase(h)) {
            --m_stats.shaders;
        }
    }
    void destroyPipeline(PipelineHandle h) override {
        if (m_pipelines.erase(h)) {
            --m_stats.pipelines;
        }
    }
    void destroyBindGroupLayout(BindGroupLayoutHandle h) override { m_layouts.erase(h); }
    void destroyBindGroup(BindGroupHandle h) override {
        if (m_groups.erase(h)) {
            --m_stats.bindGroups;
        }
    }

    void* mapBuffer(BufferHandle h) override {
        NullBuffer* b = m_buffers.get(h);
        TE_ASSERT(b && b->desc.memory != MemoryUsage::GpuOnly, "map buffer GpuOnly");
        return b ? b->cpu : nullptr;
    }
    void unmapBuffer(BufferHandle) override {}

    bool beginFrame() override {
        m_stats.drawCalls = m_stats.dispatches = m_stats.renderPasses = 0;
        return true;
    }
    TextureHandle swapchainTexture() override { return m_swapchain; }
    void swapchainSize(u32& w, u32& h) const override {
        w = m_width;
        h = m_height;
    }
    SurfaceTransform surfaceTransform() const override { return SurfaceTransform::Identity; }
    CommandList* beginCommandList(QueueType) override { return &m_cmd; }
    void submit(Span<CommandList* const>) override {}
    void endFrame() override { ++m_frame; }
    void waitIdle() override {}
    void resize(u32 w, u32 h) override {
        m_width = w;
        m_height = h;
    }
    bool readbackSwapchain(Vector<u8>& out, u32& w, u32& h) override {
        w = m_width;
        h = m_height;
        out.resize(static_cast<usize>(w) * h * 4);
        for (usize i = 0; i < out.size(); ++i) {
            out[i] = (i % 4 == 3) ? 255 : 0;
        }
        return true;
    }
    bool readbackTexture(TextureHandle t, Vector<u8>& out, u32& w, u32& h) override {
        const NullTexture* tex = m_textures.get(t);
        if (!tex) {
            return false;
        }
        w = tex->desc.width;
        h = tex->desc.height;
        out.resize(static_cast<usize>(w) * h * 4);
        for (usize i = 0; i < out.size(); ++i) {
            out[i] = (i % 4 == 3) ? 255 : 0;
        }
        return true;
    }

private:
    DeviceCaps m_caps;
    DeviceStats m_stats;
    SlotMap<NullBuffer, BufferTag> m_buffers;
    SlotMap<NullTexture, TextureTag> m_textures;
    SlotMap<NullSampler, SamplerTag> m_samplers;
    SlotMap<NullShader, ShaderTag> m_shaders;
    SlotMap<NullPipeline, PipelineTag> m_pipelines;
    SlotMap<NullBindGroupLayout, BindGroupLayoutTag> m_layouts;
    SlotMap<NullBindGroup, BindGroupTag> m_groups;
    NullCommandList m_cmd;
    TextureHandle m_swapchain;
    u32 m_width = 0, m_height = 0;
    u64 m_frame = 0;
};

} // namespace

Device* createNullDevice(const DeviceDesc& desc) {
    // Device la singleton song lau; dung new/delete thuong (duoc destroyDevice giai phong).
    return new NullDevice(desc);
}

} // namespace te::rhi
