#include "metal_common.h"

namespace te::rhi::mtl {

// ---------------------------------------------------------------------------
// Init / shutdown
// ---------------------------------------------------------------------------
MetalDevice::MetalDevice()
    : m_buffers(systemAllocator(), MemTag::Rhi), m_textures(systemAllocator(), MemTag::Rhi),
      m_samplers(systemAllocator(), MemTag::Rhi), m_shaders(systemAllocator(), MemTag::Rhi),
      m_pipelines(systemAllocator(), MemTag::Rhi), m_layouts(systemAllocator(), MemTag::Rhi),
      m_groups(systemAllocator(), MemTag::Rhi), m_lists(systemAllocator(), MemTag::Rhi),
      m_pending(systemAllocator(), MemTag::Rhi) {}

MetalDevice::~MetalDevice() {
    @autoreleasepool {
        waitIdle();
        for (MetalCommandList* l : m_lists) {
            systemAllocator().destroy(l, MemTag::Rhi);
        }
        m_lists.clear();
        m_pending.clear();
        m_groups.clear();
        m_layouts.clear();
        m_pipelines.clear();
        m_shaders.clear();
        m_samplers.clear();
        m_textures.clear();
        m_buffers.clear();
        m_drawable = nil;
        m_layer = nil;
        m_queue = nil;
        m_device = nil;
    }
}

bool MetalDevice::init(const DeviceDesc& desc) {
    @autoreleasepool {
        m_width = desc.width;
        m_height = desc.height;
        m_vsync = desc.vsync;
        m_framesInFlight = desc.framesInFlight < 1                   ? 1
                           : desc.framesInFlight > kMaxFramesInFlight ? kMaxFramesInFlight
                                                                      : desc.framesInFlight;
        m_device = MTLCreateSystemDefaultDevice();
#if TARGET_OS_OSX
        if (!m_device) {
            NSArray<id<MTLDevice>>* all = MTLCopyAllDevices();
            if (all.count > 0) {
                m_device = all[0];
            }
        }
#endif
        if (!m_device) {
            TE_LOG_ERROR("mtl", "Khong co GPU Metal");
            return false;
        }
        m_queue = [m_device newCommandQueue];
        if (!m_queue) {
            TE_LOG_ERROR("mtl", "newCommandQueue that bai");
            return false;
        }
        m_queue.label = @"TEngine";
        m_frameSem = dispatch_semaphore_create(static_cast<intptr_t>(m_framesInFlight));

        m_appleGpu = [m_device supportsFamily:MTLGPUFamilyApple1];
#if TARGET_OS_OSX
        m_depth24 = m_device.depth24Stencil8PixelFormatSupported;
#endif

        // caps
        m_caps.backend = Backend::Metal;
        m_caps.compute = true;
        m_caps.subpassInput = m_appleGpu;          // framebuffer fetch / tile memory
        m_caps.memorylessAttachment = m_appleGpu;
        m_caps.indirectDraw = false;               // Metal khong co multi-draw; backend lap tung lenh
        m_caps.indirectFirstInstance = true;
        m_caps.astc = m_appleGpu;
        m_caps.etc2 = m_appleGpu;
#if TARGET_OS_OSX
        m_caps.bc = m_device.supportsBCTextureCompression;
#else
        m_caps.bc = false;
#endif
        m_caps.maxTextureSize = 16384;
        m_caps.maxSampleCount = [m_device supportsTextureSampleCount:8] ? 8u : [m_device supportsTextureSampleCount:4] ? 4u : 1u;
        m_caps.maxUniformBufferRange = 65536;
        m_caps.maxBoundBindGroups = kMaxBindGroups;
        m_caps.uniformBufferAlignment = 256; // setVertexBuffer offset: macOS 256, Apple GPU 16; lay chung 256
        m_caps.swapchainFormat = Format::BGRA8_UNORM;
        std::snprintf(m_caps.gpuName, sizeof(m_caps.gpuName), "%s", m_device.name.UTF8String);
        std::snprintf(m_caps.driverInfo, sizeof(m_caps.driverInfo), "Metal%s%s", m_appleGpu ? " (Apple GPU)" : "",
                      m_device.hasUnifiedMemory ? ", unified memory" : "");

        // swapchain: CAMetalLayer tu host (SDL_Metal_GetLayer / UIView.layer)
        if (desc.nativeWindow) {
            m_layer = (__bridge CAMetalLayer*)desc.nativeWindow;
            m_layer.device = m_device;
            m_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
            m_layer.framebufferOnly = NO; // cho readbackSwapchain
            m_layer.maximumDrawableCount = m_framesInFlight >= 3 ? 3 : 2;
            if (m_width && m_height) {
                m_layer.drawableSize = CGSizeMake(static_cast<CGFloat>(m_width), static_cast<CGFloat>(m_height));
            }
#if TARGET_OS_OSX
            m_layer.displaySyncEnabled = m_vsync ? YES : NO;
#endif
            TextureRes sw;
            sw.swapchain = true;
            sw.format = MTLPixelFormatBGRA8Unorm;
            sw.desc.format = Format::BGRA8_UNORM;
            sw.desc.width = m_width;
            sw.desc.height = m_height;
            sw.desc.usage = TextureUsage::RenderTarget | TextureUsage::TransferSrc;
            m_swapchainTex = m_textures.insert(sw);
        } else {
            TE_LOG_INFO("mtl", "Khong co CAMetalLayer: device headless (offscreen)");
        }
        TE_LOG_INFO("mtl", "Metal device san sang: %s (%s; frames in flight %u, vsync %d%s)", m_caps.gpuName,
                    m_caps.driverInfo, m_framesInFlight, m_vsync ? 1 : 0, headless() ? ", headless" : "");
        return true;
    }
}

MTLPixelFormat MetalDevice::pixelFormat(Format f) const { return toMtl(f, m_depth24); }

// ---------------------------------------------------------------------------
// Resources
// ---------------------------------------------------------------------------
BufferHandle MetalDevice::createBuffer(const BufferDesc& desc, Span<const u8> initialData) {
    @autoreleasepool {
        TE_ASSERT(desc.size > 0, "createBuffer: size = 0");
        BufferRes b;
        b.size = desc.size;
        b.memory = desc.memory;
        // Phase 0: shared cho moi loai (Apple GPU unified memory). Intel Mac: van dung, cham hon private.
        b.buffer = [m_device newBufferWithLength:static_cast<NSUInteger>(desc.size) options:MTLResourceStorageModeShared];
        if (!b.buffer) {
            TE_LOG_ERROR("mtl", "newBufferWithLength(%llu) that bai", static_cast<unsigned long long>(desc.size));
            return {};
        }
        if (desc.debugName) {
            b.buffer.label = nsString(desc.debugName);
        }
        if (!initialData.empty()) {
            TE_ASSERT(initialData.size() <= desc.size);
            std::memcpy(b.buffer.contents, initialData.data(), initialData.size());
        }
        ++m_stats.buffers;
        m_stats.bufferBytes += desc.size;
        return m_buffers.insert(b);
    }
}

TextureHandle MetalDevice::createTexture(const TextureDesc& desc) {
    @autoreleasepool {
        TextureRes t;
        t.desc = desc;
        t.format = pixelFormat(desc.format);
        if (t.format == MTLPixelFormatInvalid) {
            TE_LOG_ERROR("mtl", "createTexture: format %d khong ho tro", static_cast<int>(desc.format));
            return {};
        }
        MTLTextureDescriptor* td = [[MTLTextureDescriptor alloc] init];
        switch (desc.type) {
        case TextureType::Tex2DArray: td.textureType = MTLTextureType2DArray; break;
        case TextureType::TexCube: td.textureType = MTLTextureTypeCube; break;
        case TextureType::Tex3D: td.textureType = MTLTextureType3D; break;
        default: td.textureType = desc.sampleCount > 1 ? MTLTextureType2DMultisample : MTLTextureType2D; break;
        }
        td.pixelFormat = t.format;
        td.width = desc.width;
        td.height = desc.height;
        td.depth = desc.type == TextureType::Tex3D ? desc.depth : 1;
        td.mipmapLevelCount = desc.mipLevels;
        td.arrayLength = desc.type == TextureType::TexCube ? 1 : desc.arrayLayers;
        td.sampleCount = desc.sampleCount;
        MTLTextureUsage usage = 0;
        if (has(desc.usage, TextureUsage::Sampled) || has(desc.usage, TextureUsage::InputAttachment)) {
            usage |= MTLTextureUsageShaderRead;
        }
        if (has(desc.usage, TextureUsage::Storage)) {
            usage |= MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        }
        const bool attachment = has(desc.usage, TextureUsage::RenderTarget) || has(desc.usage, TextureUsage::DepthStencil);
        if (attachment) {
            usage |= MTLTextureUsageRenderTarget;
        }
        td.usage = usage;
        const bool memoryless = attachment && has(desc.usage, TextureUsage::Transient) && m_appleGpu &&
                                !has(desc.usage, TextureUsage::Sampled) && !has(desc.usage, TextureUsage::TransferSrc);
        td.storageMode = memoryless ? MTLStorageModeMemoryless : MTLStorageModePrivate;
        t.texture = [m_device newTextureWithDescriptor:td];
        if (!t.texture) {
            TE_LOG_ERROR("mtl", "newTextureWithDescriptor that bai (%ux%u)", desc.width, desc.height);
            return {};
        }
        if (desc.debugName) {
            t.texture.label = nsString(desc.debugName);
        }
        t.bytes = memoryless ? 0 : estimateTextureBytes(desc);
        ++m_stats.textures;
        m_stats.textureBytes += t.bytes;
        return m_textures.insert(t);
    }
}

SamplerHandle MetalDevice::createSampler(const SamplerDesc& desc) {
    @autoreleasepool {
        MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
        sd.minFilter = toMtl(desc.minFilter);
        sd.magFilter = toMtl(desc.magFilter);
        sd.mipFilter = toMtlMip(desc.mipFilter);
        sd.sAddressMode = toMtl(desc.addressU);
        sd.tAddressMode = toMtl(desc.addressV);
        sd.rAddressMode = toMtl(desc.addressW);
        const f32 aniso = desc.maxAnisotropy < 1.0f ? 1.0f : desc.maxAnisotropy > 16.0f ? 16.0f : desc.maxAnisotropy;
        sd.maxAnisotropy = static_cast<NSUInteger>(aniso);
        if (desc.compareEnable) {
            sd.compareFunction = toMtl(desc.compareOp);
        }
        sd.normalizedCoordinates = YES;
        SamplerRes s;
        s.sampler = [m_device newSamplerStateWithDescriptor:sd];
        if (!s.sampler) {
            TE_LOG_ERROR("mtl", "newSamplerStateWithDescriptor that bai");
            return {};
        }
        ++m_stats.samplers;
        return m_samplers.insert(s);
    }
}

ShaderHandle MetalDevice::createShader(const ShaderDesc& desc) {
    @autoreleasepool {
        MslBlobView view;
        if (!parseMslBlob(desc.bytecode.data(), desc.bytecode.size(), view)) {
            TE_LOG_ERROR("mtl", "createShader '%s': blob MSL sai dinh dang (can sinh bang te_spv2msl)",
                         desc.debugName ? desc.debugName : "?");
            return {};
        }
        MTLCompileOptions* opts = [[MTLCompileOptions alloc] init];
        opts.languageVersion = MTLLanguageVersion2_1;
        NSError* err = nil;
        id<MTLLibrary> lib = [m_device newLibraryWithSource:nsString(view.source) options:opts error:&err];
        if (!lib) {
            TE_LOG_ERROR("mtl", "Compile MSL '%s' that bai: %s", desc.debugName ? desc.debugName : "?",
                         err ? err.localizedDescription.UTF8String : "?");
            return {};
        }
        if (err) { // warning
            TE_LOG_WARN("mtl", "MSL '%s': %s", desc.debugName ? desc.debugName : "?", err.localizedDescription.UTF8String);
        }
        // SPIRV-Cross doi entry "main" -> "main0"
        const char* entry = (desc.entryPoint && std::strcmp(desc.entryPoint, "main") != 0) ? desc.entryPoint : "main0";
        ShaderRes s;
        s.function = [lib newFunctionWithName:nsString(entry)];
        if (!s.function) {
            TE_LOG_ERROR("mtl", "Shader '%s': khong co entry '%s'", desc.debugName ? desc.debugName : "?", entry);
            return {};
        }
        if (desc.debugName) {
            s.function.label = nsString(desc.debugName);
        }
        s.stage = desc.stage;
        for (u32 i = 0; i < view.header.bindingCount; ++i) {
            s.bindings.pushBack(view.bindings[i]);
        }
        for (u32 i = 0; i < 3; ++i) {
            s.workgroup[i] = view.header.workgroup[i];
        }
        ++m_stats.shaders;
        return m_shaders.insert(std::move(s));
    }
}

bool MetalDevice::fillSlots(PipelineRes& p, u32 stage, const ShaderRes& s, const char* debugName) {
    StageSlots& slots = p.slots[stage];
    for (const MslBinding& b : s.bindings) {
        if (b.set >= kMaxBindGroups || b.binding >= kMaxBindings) {
            TE_LOG_ERROR("mtl", "Pipeline '%s': set %u binding %u vuot gioi han (%u set x %u binding)",
                         debugName ? debugName : "?", b.set, b.binding, kMaxBindGroups, kMaxBindings);
            return false;
        }
        switch (static_cast<MslBindingKind>(b.kind)) {
        case MslBindingKind::Buffer: slots.buffer[b.set][b.binding] = b.slot; break;
        case MslBindingKind::Texture: slots.texture[b.set][b.binding] = b.slot; break;
        case MslBindingKind::Sampler: slots.sampler[b.set][b.binding] = b.slot; break;
        }
    }
    return true;
}

PipelineHandle MetalDevice::createRenderPipeline(const RenderPipelineDesc& desc) {
    @autoreleasepool {
        const ShaderRes* vs = m_shaders.get(desc.vertex);
        const ShaderRes* fs = m_shaders.get(desc.fragment);
        TE_ASSERT(vs, "render pipeline can vertex shader");
        if (!vs) {
            return {};
        }
        PipelineRes p;
        if (!fillSlots(p, kStageVertex, *vs, desc.debugName) || (fs && !fillSlots(p, kStageFragment, *fs, desc.debugName))) {
            return {};
        }

        MTLRenderPipelineDescriptor* pd = [[MTLRenderPipelineDescriptor alloc] init];
        pd.vertexFunction = vs->function;
        pd.fragmentFunction = fs ? fs->function : nil;
        if (desc.debugName) {
            pd.label = nsString(desc.debugName);
        }
        // Vertex layout: binding v -> [[buffer(kMslVertexBufferBase - v)]]
        if (!desc.vertexAttributes.empty()) {
            MTLVertexDescriptor* vd = [[MTLVertexDescriptor alloc] init];
            for (const VertexAttribute& a : desc.vertexAttributes) {
                TE_ASSERT(a.binding < kMslMaxVertexBindings);
                const MTLVertexFormat fmt = toMtlVertex(a.format);
                if (fmt == MTLVertexFormatInvalid) {
                    TE_LOG_ERROR("mtl", "Pipeline '%s': vertex format %d khong ho tro", desc.debugName ? desc.debugName : "?",
                                 static_cast<int>(a.format));
                    return {};
                }
                vd.attributes[a.location].format = fmt;
                vd.attributes[a.location].offset = a.offset;
                vd.attributes[a.location].bufferIndex = kMslVertexBufferBase - a.binding;
            }
            u32 idx = 0;
            for (const VertexBinding& b : desc.vertexBindings) {
                const NSUInteger slot = kMslVertexBufferBase - idx;
                vd.layouts[slot].stride = b.stride;
                vd.layouts[slot].stepFunction = b.perInstance ? MTLVertexStepFunctionPerInstance : MTLVertexStepFunctionPerVertex;
                vd.layouts[slot].stepRate = 1;
                ++idx;
            }
            pd.vertexDescriptor = vd;
        }
        u32 ci = 0;
        for (const ColorTargetState& ct : desc.colorTargets) {
            MTLRenderPipelineColorAttachmentDescriptor* a = pd.colorAttachments[ci++];
            a.pixelFormat = pixelFormat(ct.format);
            a.writeMask = toMtlWriteMask(ct.writeMask);
            a.blendingEnabled = ct.blendEnable ? YES : NO;
            if (ct.blendEnable) {
                a.sourceRGBBlendFactor = toMtl(ct.srcColor);
                a.destinationRGBBlendFactor = toMtl(ct.dstColor);
                a.rgbBlendOperation = toMtl(ct.colorOp);
                a.sourceAlphaBlendFactor = toMtl(ct.srcAlpha);
                a.destinationAlphaBlendFactor = toMtl(ct.dstAlpha);
                a.alphaBlendOperation = toMtl(ct.alphaOp);
            }
        }
        if (desc.depthStencil.format != Format::Undefined) {
            const MTLPixelFormat df = pixelFormat(desc.depthStencil.format);
            pd.depthAttachmentPixelFormat = df;
            if (formatHasStencil(desc.depthStencil.format)) {
                pd.stencilAttachmentPixelFormat = df;
            }
        }
        pd.rasterSampleCount = desc.sampleCount > 1 ? desc.sampleCount : 1;
        pd.alphaToCoverageEnabled = desc.alphaToCoverage && desc.sampleCount > 1 ? YES : NO;
        switch (desc.topology) {
        case PrimitiveTopology::LineList: pd.inputPrimitiveTopology = MTLPrimitiveTopologyClassLine; break;
        case PrimitiveTopology::PointList: pd.inputPrimitiveTopology = MTLPrimitiveTopologyClassPoint; break;
        default: pd.inputPrimitiveTopology = MTLPrimitiveTopologyClassTriangle; break;
        }

        NSError* err = nil;
        p.render = [m_device newRenderPipelineStateWithDescriptor:pd error:&err];
        if (!p.render) {
            TE_LOG_ERROR("mtl", "newRenderPipelineState '%s' that bai: %s", desc.debugName ? desc.debugName : "?",
                         err ? err.localizedDescription.UTF8String : "?");
            return {};
        }
        MTLDepthStencilDescriptor* dsd = [[MTLDepthStencilDescriptor alloc] init];
        if (desc.depthStencil.format != Format::Undefined && desc.depthStencil.depthTest) {
            dsd.depthCompareFunction = toMtl(desc.depthStencil.depthCompare);
            dsd.depthWriteEnabled = desc.depthStencil.depthWrite ? YES : NO;
        } else {
            dsd.depthCompareFunction = MTLCompareFunctionAlways;
            dsd.depthWriteEnabled = desc.depthStencil.format != Format::Undefined && desc.depthStencil.depthWrite ? YES : NO;
        }
        p.depthStencil = [m_device newDepthStencilStateWithDescriptor:dsd];
        p.cull = toMtl(desc.cullMode);
        p.winding = toMtl(desc.frontFace);
        p.primitive = toMtl(desc.topology);
        p.isCompute = false;
        ++m_stats.pipelines;
        return m_pipelines.insert(p);
    }
}

PipelineHandle MetalDevice::createComputePipeline(const ComputePipelineDesc& desc) {
    @autoreleasepool {
        const ShaderRes* cs = m_shaders.get(desc.compute);
        TE_ASSERT(cs, "compute pipeline can compute shader");
        if (!cs) {
            return {};
        }
        PipelineRes p;
        if (!fillSlots(p, kStageCompute, *cs, desc.debugName)) {
            return {};
        }
        NSError* err = nil;
        p.compute = [m_device newComputePipelineStateWithFunction:cs->function error:&err];
        if (!p.compute) {
            TE_LOG_ERROR("mtl", "newComputePipelineState '%s' that bai: %s", desc.debugName ? desc.debugName : "?",
                         err ? err.localizedDescription.UTF8String : "?");
            return {};
        }
        p.workgroup = MTLSizeMake(cs->workgroup[0], cs->workgroup[1], cs->workgroup[2]);
        p.isCompute = true;
        ++m_stats.pipelines;
        return m_pipelines.insert(p);
    }
}

BindGroupLayoutHandle MetalDevice::createBindGroupLayout(const BindGroupLayoutDesc& desc) {
    LayoutRes l;
    for (const BindGroupLayoutEntry& e : desc.entries) {
        TE_ASSERT(e.binding < kMaxBindings, "binding vuot kMaxBindings");
        l.entries.pushBack(e);
        if (e.type == BindingType::UniformBufferDynamic) {
            ++l.dynamicCount;
        }
    }
    return m_layouts.insert(std::move(l));
}

BindGroupHandle MetalDevice::createBindGroup(const BindGroupDesc& desc) {
    const LayoutRes* layout = m_layouts.get(desc.layout);
    TE_ASSERT(layout, "createBindGroup: layout khong hop le");
    if (!layout) {
        return {};
    }
    GroupRes g;
    g.dynamicCount = layout->dynamicCount;
    for (const BindGroupEntry& e : desc.entries) {
        GroupEntry ge;
        ge.entry = e;
        bool found = false;
        for (const BindGroupLayoutEntry& le : layout->entries) {
            if (le.binding == e.binding) {
                ge.type = le.type;
                found = true;
                break;
            }
        }
        TE_ASSERT(found, "createBindGroup: binding khong co trong layout");
        if (!found) {
            continue;
        }
        if (ge.type == BindingType::UniformBufferDynamic) { // thu tu dynamic offset = theo binding tang dan
            u32 rank = 0;
            for (const BindGroupLayoutEntry& le : layout->entries) {
                if (le.type == BindingType::UniformBufferDynamic && le.binding < e.binding) {
                    ++rank;
                }
            }
            ge.dynamicIndex = rank;
        }
        g.entries.pushBack(ge);
    }
    ++m_stats.bindGroups;
    return m_groups.insert(std::move(g));
}

void MetalDevice::destroyBuffer(BufferHandle h) {
    if (BufferRes* b = m_buffers.get(h)) {
        m_stats.bufferBytes -= b->size;
        --m_stats.buffers;
        m_buffers.erase(h); // ARC: command buffer dang dung van giu tham chieu
    }
}
void MetalDevice::destroyTexture(TextureHandle h) {
    if (TextureRes* t = m_textures.get(h)) {
        if (t->swapchain) {
            return;
        }
        m_stats.textureBytes -= t->bytes;
        --m_stats.textures;
        m_textures.erase(h);
    }
}
void MetalDevice::destroySampler(SamplerHandle h) {
    if (m_samplers.erase(h)) {
        --m_stats.samplers;
    }
}
void MetalDevice::destroyShader(ShaderHandle h) {
    if (m_shaders.erase(h)) {
        --m_stats.shaders;
    }
}
void MetalDevice::destroyPipeline(PipelineHandle h) {
    if (m_pipelines.erase(h)) {
        --m_stats.pipelines;
    }
}
void MetalDevice::destroyBindGroupLayout(BindGroupLayoutHandle h) { m_layouts.erase(h); }
void MetalDevice::destroyBindGroup(BindGroupHandle h) {
    if (m_groups.erase(h)) {
        --m_stats.bindGroups;
    }
}

void* MetalDevice::mapBuffer(BufferHandle h) {
    BufferRes* b = m_buffers.get(h);
    TE_ASSERT(b, "mapBuffer: buffer khong hop le");
    return b ? b->buffer.contents : nullptr;
}
void MetalDevice::unmapBuffer(BufferHandle) {}

// ---------------------------------------------------------------------------
// Frame loop
// ---------------------------------------------------------------------------
bool MetalDevice::beginFrame() {
    @autoreleasepool {
        TE_ASSERT(!m_frameOpen, "beginFrame goi 2 lan");
        dispatch_semaphore_wait(m_frameSem, DISPATCH_TIME_FOREVER);
        if (!headless()) {
            m_drawable = [m_layer nextDrawable];
            if (!m_drawable) {
                dispatch_semaphore_signal(m_frameSem);
                return false;
            }
            TextureRes* sw = m_textures.get(m_swapchainTex);
            sw->texture = m_drawable.texture;
            sw->desc.width = static_cast<u32>(sw->texture.width);
            sw->desc.height = static_cast<u32>(sw->texture.height);
            m_width = sw->desc.width;
            m_height = sw->desc.height;
        }
        m_used = 0;
        m_pending.clear();
        m_stats.drawCalls = m_stats.dispatches = m_stats.renderPasses = 0;
        m_frameOpen = true;
        return true;
    }
}

TextureHandle MetalDevice::swapchainTexture() {
    TE_ASSERT(m_frameOpen, "swapchainTexture() ngoai frame");
    return headless() ? TextureHandle{} : m_swapchainTex;
}

CommandList* MetalDevice::beginCommandList(QueueType) {
    @autoreleasepool {
        TE_ASSERT(m_frameOpen, "beginCommandList ngoai frame");
        if (m_used == m_lists.size()) {
            m_lists.pushBack(systemAllocator().create<MetalCommandList>(MemTag::Rhi, *this));
        }
        MetalCommandList* l = m_lists[m_used++];
        l->begin([m_queue commandBuffer]);
        return l;
    }
}

void MetalDevice::submit(Span<CommandList* const> lists) {
    TE_ASSERT(m_frameOpen);
    for (CommandList* l : lists) {
        MetalCommandList* ml = static_cast<MetalCommandList*>(l);
        ml->end();
        m_pending.pushBack(ml);
    }
}

void MetalDevice::commitPending() {
    for (MetalCommandList* l : m_pending) {
        [l->handle() commit];
    }
    m_pending.clear();
}

void MetalDevice::endFrame() {
    @autoreleasepool {
        TE_ASSERT(m_frameOpen, "endFrame khi chua beginFrame");
        // Command buffer cuoi cua frame: present + bao semaphore khi GPU xong. Present tren chinh command buffer
        // ve cuoi cung vao drawable (khuyen nghi cua Apple); khong co thi dung command buffer rong.
        id<MTLCommandBuffer> last = nil;
        if (!m_pending.empty()) {
            last = m_pending.back()->handle();
            for (usize i = 0; i + 1 < m_pending.size(); ++i) {
                [m_pending[i]->handle() commit];
            }
            m_pending.clear();
        } else {
            last = [m_queue commandBuffer];
        }
        if (!headless() && m_drawable) {
            [last presentDrawable:m_drawable];
        }
        dispatch_semaphore_t sem = m_frameSem;
        [last addCompletedHandler:^(id<MTLCommandBuffer> doneCb) {
          TE_UNUSED(doneCb);
          dispatch_semaphore_signal(sem);
        }];
        [last commit];
        m_drawable = nil;
        m_frameOpen = false;
        ++m_frameIndex;
    }
}

void MetalDevice::waitIdle() {
    @autoreleasepool {
        if (!m_queue) {
            return;
        }
        commitPending();
        id<MTLCommandBuffer> cb = [m_queue commandBuffer];
        [cb commit];
        [cb waitUntilCompleted];
    }
}

void MetalDevice::resize(u32 width, u32 height) {
    if (headless() || (width == m_width && height == m_height) || width == 0 || height == 0) {
        return;
    }
    m_width = width;
    m_height = height;
    m_layer.drawableSize = CGSizeMake(static_cast<CGFloat>(width), static_cast<CGFloat>(height));
}

// ---------------------------------------------------------------------------
// Readback
// ---------------------------------------------------------------------------
bool MetalDevice::readbackMtl(id<MTLTexture> tex, MTLPixelFormat format, Vector<u8>& out, u32& w, u32& h) {
    @autoreleasepool {
        if (format != MTLPixelFormatBGRA8Unorm && format != MTLPixelFormatBGRA8Unorm_sRGB &&
            format != MTLPixelFormatRGBA8Unorm && format != MTLPixelFormatRGBA8Unorm_sRGB) {
            TE_LOG_ERROR("mtl", "readback: chi ho tro RGBA8/BGRA8");
            return false;
        }
        commitPending();
        w = static_cast<u32>(tex.width);
        h = static_cast<u32>(tex.height);
        const NSUInteger rowBytes = static_cast<NSUInteger>(w) * 4;
        const NSUInteger bytes = rowBytes * h;
        id<MTLBuffer> staging = [m_device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
        if (!staging) {
            return false;
        }
        id<MTLCommandBuffer> cb = [m_queue commandBuffer];
        id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
        [blit copyFromTexture:tex
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(0, 0, 0)
                      sourceSize:MTLSizeMake(w, h, 1)
                        toBuffer:staging
               destinationOffset:0
          destinationBytesPerRow:rowBytes
        destinationBytesPerImage:bytes];
        [blit endEncoding];
        [cb commit];
        [cb waitUntilCompleted];

        out.resize(static_cast<usize>(bytes));
        const u8* src = static_cast<const u8*>(staging.contents);
        const bool bgra = format == MTLPixelFormatBGRA8Unorm || format == MTLPixelFormatBGRA8Unorm_sRGB;
        for (usize i = 0; i < out.size(); i += 4) {
            out[i + 0] = bgra ? src[i + 2] : src[i + 0];
            out[i + 1] = src[i + 1];
            out[i + 2] = bgra ? src[i + 0] : src[i + 2];
            out[i + 3] = src[i + 3];
        }
        return true;
    }
}

bool MetalDevice::readbackSwapchain(Vector<u8>& out, u32& w, u32& h) {
    TE_ASSERT(m_frameOpen, "readbackSwapchain: goi giua beginFrame/endFrame");
    if (headless() || !m_frameOpen || !m_drawable) {
        return false;
    }
    return readbackMtl(m_drawable.texture, m_drawable.texture.pixelFormat, out, w, h);
}

bool MetalDevice::readbackTexture(TextureHandle texture, Vector<u8>& out, u32& w, u32& h) {
    TE_ASSERT(m_frameOpen, "readbackTexture: goi giua beginFrame/endFrame");
    TextureRes* t = m_textures.get(texture);
    if (!t || !t->texture || !m_frameOpen) {
        return false;
    }
    return readbackMtl(t->texture, t->format, out, w, h);
}

} // namespace te::rhi::mtl

namespace te::rhi {

Device* createMetalDevice(const DeviceDesc& desc) {
    mtl::MetalDevice* dev = new mtl::MetalDevice();
    if (!dev->init(desc)) {
        delete dev;
        return nullptr;
    }
    return dev;
}

} // namespace te::rhi
