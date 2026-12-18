// VulkanDevice: tao/huy resource (buffer, texture, sampler, shader, pipeline, bind group).
#include "vulkan_device.h"

#include <cstdio>
#include <cstring>

namespace te::rhi::vk {

// ---------------------------------------------------------------------------
// Buffer
// ---------------------------------------------------------------------------
BufferHandle VulkanDevice::createBuffer(const BufferDesc& desc, Span<const u8> initialData) {
    TE_ASSERT(desc.size > 0);
    TE_ASSERT(initialData.empty() || initialData.size() <= desc.size);
    BufferRes b;
    b.size = desc.size;
    b.memory = desc.memory;

    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = desc.size;
    bci.usage = toVk(desc.usage);
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    const bool needStaging = desc.memory == MemoryUsage::GpuOnly && !initialData.empty();
    if (needStaging) {
        bci.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    }

    VmaAllocationCreateInfo aci{};
    switch (desc.memory) {
    case MemoryUsage::GpuOnly: aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE; break;
    case MemoryUsage::CpuToGpu:
        aci.usage = VMA_MEMORY_USAGE_AUTO;
        aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        break;
    case MemoryUsage::GpuToCpu:
        aci.usage = VMA_MEMORY_USAGE_AUTO;
        aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        break;
    }
    VmaAllocationInfo info{};
    const VkResult r = vmaCreateBuffer(m_vma, &bci, &aci, &b.buffer, &b.alloc, &info);
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vmaCreateBuffer(%llu B) that bai: %s", static_cast<unsigned long long>(desc.size),
                     resultName(r));
        return {};
    }
    b.mapped = info.pMappedData;
    VkMemoryPropertyFlags memFlags = 0;
    vmaGetAllocationMemoryProperties(m_vma, b.alloc, &memFlags);
    b.coherent = (memFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    setDebugName(VK_OBJECT_TYPE_BUFFER, handleToU64(b.buffer), desc.debugName);

    if (!initialData.empty()) {
        if (b.mapped) {
            std::memcpy(b.mapped, initialData.data(), initialData.size());
            if (!b.coherent) {
                vmaFlushAllocation(m_vma, b.alloc, 0, VK_WHOLE_SIZE);
            }
        } else {
            // Staging dong bo (Phase 0). TODO: staging ring + transfer queue.
            VkBufferCreateInfo sci{};
            sci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            sci.size = initialData.size();
            sci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            VmaAllocationCreateInfo sai{};
            sai.usage = VMA_MEMORY_USAGE_AUTO;
            sai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            VkBuffer staging = VK_NULL_HANDLE;
            VmaAllocation stagingAlloc = VK_NULL_HANDLE;
            VmaAllocationInfo sinfo{};
            TE_VK_CHECK(vmaCreateBuffer(m_vma, &sci, &sai, &staging, &stagingAlloc, &sinfo));
            std::memcpy(sinfo.pMappedData, initialData.data(), initialData.size());
            vmaFlushAllocation(m_vma, stagingAlloc, 0, VK_WHOLE_SIZE);
            VkCommandBuffer cb = beginImmediate();
            VkBufferCopy region{0, 0, initialData.size()};
            vkCmdCopyBuffer(cb, staging, b.buffer, 1, &region);
            endImmediate(cb);
            vmaDestroyBuffer(m_vma, staging, stagingAlloc);
        }
    }
    ++m_stats.buffers;
    m_stats.bufferBytes += info.size;
    b.size = info.size;
    return m_buffers.insert(b);
}

void VulkanDevice::destroyBuffer(BufferHandle h) {
    if (BufferRes* b = m_buffers.get(h)) {
        pushGarbage(Garbage::Kind::Buffer, handleToU64(b->buffer), b->alloc);
        m_stats.bufferBytes -= b->size;
        --m_stats.buffers;
        m_buffers.erase(h);
    }
}

void* VulkanDevice::mapBuffer(BufferHandle h) {
    BufferRes* b = m_buffers.get(h);
    TE_ASSERT(b && b->mapped, "mapBuffer: buffer khong host-visible");
    return b ? b->mapped : nullptr;
}

void VulkanDevice::unmapBuffer(BufferHandle h) {
    BufferRes* b = m_buffers.get(h);
    if (b && !b->coherent) {
        vmaFlushAllocation(m_vma, b->alloc, 0, VK_WHOLE_SIZE);
    }
}

// ---------------------------------------------------------------------------
// Texture / Sampler
// ---------------------------------------------------------------------------
TextureHandle VulkanDevice::createTexture(const TextureDesc& desc) {
    TE_ASSERT(desc.width > 0 && desc.height > 0 && desc.mipLevels > 0 && desc.arrayLayers > 0);
    TextureRes t;
    t.desc = desc;
    t.vkFormat = toVkFormat(desc.format);
    const bool depth = isDepthFormat(desc.format);
    t.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    if (depth) {
        t.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        if (formatHasStencil(desc.format)) {
            t.aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
        }
    }

    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = desc.type == TextureType::Tex3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ici.format = t.vkFormat;
    ici.extent = {desc.width, desc.height, desc.type == TextureType::Tex3D ? desc.depth : 1u};
    ici.mipLevels = desc.mipLevels;
    ici.arrayLayers = desc.type == TextureType::TexCube ? 6u : desc.arrayLayers;
    ici.samples = toVkSamples(desc.sampleCount);
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = toVk(desc.usage, depth);
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (desc.type == TextureType::TexCube) {
        ici.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }

    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VmaAllocationInfo info{};
    VkResult r = VK_ERROR_UNKNOWN;
    if (has(desc.usage, TextureUsage::Transient) && m_caps.memorylessAttachment) {
        // Memoryless (TBDR): khong ton DRAM. Fallback neu driver tu choi.
        VmaAllocationCreateInfo lazy = aci;
        lazy.usage = VMA_MEMORY_USAGE_GPU_LAZILY_ALLOCATED;
        r = vmaCreateImage(m_vma, &ici, &lazy, &t.image, &t.alloc, &info);
    }
    if (r != VK_SUCCESS) {
        ici.usage &= ~static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT);
        r = vmaCreateImage(m_vma, &ici, &aci, &t.image, &t.alloc, &info);
    }
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vmaCreateImage %ux%u fmt %d that bai: %s", desc.width, desc.height,
                     static_cast<int>(desc.format), resultName(r));
        return {};
    }
    t.bytes = info.size;

    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = t.image;
    switch (desc.type) {
    case TextureType::Tex2D: vci.viewType = VK_IMAGE_VIEW_TYPE_2D; break;
    case TextureType::Tex2DArray: vci.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY; break;
    case TextureType::TexCube: vci.viewType = VK_IMAGE_VIEW_TYPE_CUBE; break;
    case TextureType::Tex3D: vci.viewType = VK_IMAGE_VIEW_TYPE_3D; break;
    }
    vci.format = t.vkFormat;
    // View dung cho sampling: depth-only aspect (sampler khong doc stencil)
    vci.subresourceRange = {static_cast<VkImageAspectFlags>(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT),
                            0, desc.mipLevels, 0, ici.arrayLayers};
    if (depth && formatHasStencil(desc.format) && !has(desc.usage, TextureUsage::Sampled)) {
        vci.subresourceRange.aspectMask = t.aspect; // attachment can ca depth+stencil
    }
    TE_VK_CHECK(vkCreateImageView(m_device, &vci, nullptr, &t.view));
    setDebugName(VK_OBJECT_TYPE_IMAGE, handleToU64(t.image), desc.debugName);
    ++m_stats.textures;
    m_stats.textureBytes += t.bytes;
    return m_textures.insert(t);
}

void VulkanDevice::destroyTexture(TextureHandle h) {
    TextureRes* t = m_textures.get(h);
    if (!t) {
        return;
    }
    TE_ASSERT(!t->swapchain, "khong duoc destroy swapchain texture");
    invalidateFramebuffers(t->view);
    pushGarbage(Garbage::Kind::ImageView, handleToU64(t->view));
    pushGarbage(Garbage::Kind::Image, handleToU64(t->image), t->alloc);
    m_stats.textureBytes -= t->bytes;
    --m_stats.textures;
    m_textures.erase(h);
}

SamplerHandle VulkanDevice::createSampler(const SamplerDesc& desc) {
    VkSamplerCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    ci.magFilter = toVk(desc.magFilter);
    ci.minFilter = toVk(desc.minFilter);
    ci.mipmapMode = toVkMip(desc.mipFilter);
    ci.addressModeU = toVk(desc.addressU);
    ci.addressModeV = toVk(desc.addressV);
    ci.addressModeW = toVk(desc.addressW);
    ci.mipLodBias = desc.mipLodBias;
    ci.anisotropyEnable = desc.maxAnisotropy > 1.0f ? VK_TRUE : VK_FALSE;
    ci.maxAnisotropy = desc.maxAnisotropy > m_props.limits.maxSamplerAnisotropy ? m_props.limits.maxSamplerAnisotropy
                                                                                : desc.maxAnisotropy;
    ci.compareEnable = desc.compareEnable ? VK_TRUE : VK_FALSE;
    ci.compareOp = toVk(desc.compareOp);
    ci.minLod = 0.0f;
    ci.maxLod = VK_LOD_CLAMP_NONE;
    SamplerRes s;
    TE_VK_CHECK(vkCreateSampler(m_device, &ci, nullptr, &s.sampler));
    ++m_stats.samplers;
    return m_samplers.insert(s);
}

void VulkanDevice::destroySampler(SamplerHandle h) {
    if (SamplerRes* s = m_samplers.get(h)) {
        pushGarbage(Garbage::Kind::Sampler, handleToU64(s->sampler));
        --m_stats.samplers;
        m_samplers.erase(h);
    }
}

// ---------------------------------------------------------------------------
// Shader / Pipeline
// ---------------------------------------------------------------------------
ShaderHandle VulkanDevice::createShader(const ShaderDesc& desc) {
    TE_ASSERT(!desc.bytecode.empty() && (desc.bytecode.size() % 4) == 0, "SPIR-V khong hop le");
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = desc.bytecode.size();
    ci.pCode = reinterpret_cast<const u32*>(desc.bytecode.data());
    ShaderRes s;
    s.stage = desc.stage;
    std::snprintf(s.entry, sizeof(s.entry), "%s", desc.entryPoint ? desc.entryPoint : "main");
    const VkResult r = vkCreateShaderModule(m_device, &ci, nullptr, &s.module);
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vkCreateShaderModule(%s): %s", desc.debugName ? desc.debugName : "?", resultName(r));
        return {};
    }
    setDebugName(VK_OBJECT_TYPE_SHADER_MODULE, handleToU64(s.module), desc.debugName);
    ++m_stats.shaders;
    return m_shaders.insert(s);
}

void VulkanDevice::destroyShader(ShaderHandle h) {
    if (ShaderRes* s = m_shaders.get(h)) {
        pushGarbage(Garbage::Kind::ShaderModule, handleToU64(s->module));
        --m_stats.shaders;
        m_shaders.erase(h);
    }
}

VkPipelineLayout VulkanDevice::createPipelineLayout(Span<const BindGroupLayoutHandle> layouts) {
    TE_ASSERT(layouts.size() <= kMaxBindGroups, "toi da 4 bind group");
    VkDescriptorSetLayout sets[kMaxBindGroups];
    u32 n = 0;
    for (BindGroupLayoutHandle h : layouts) {
        const LayoutRes* l = m_layouts.get(h);
        TE_ASSERT(l, "bind group layout khong hop le");
        if (!l || n >= kMaxBindGroups) {
            return VK_NULL_HANDLE;
        }
        sets[n++] = l->layout;
    }
    VkPipelineLayoutCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ci.setLayoutCount = n;
    ci.pSetLayouts = sets;
    VkPipelineLayout pl = VK_NULL_HANDLE;
    TE_VK_CHECK(vkCreatePipelineLayout(m_device, &ci, nullptr, &pl));
    return pl;
}

PipelineHandle VulkanDevice::createRenderPipeline(const RenderPipelineDesc& desc) {
    const ShaderRes* vs = m_shaders.get(desc.vertex);
    const ShaderRes* fs = m_shaders.get(desc.fragment);
    TE_ASSERT(vs, "render pipeline can vertex shader");
    TE_ASSERT(desc.vertexBindings.size() <= kMaxVertexBindings && desc.vertexAttributes.size() <= kMaxVertexAttributes);
    TE_ASSERT(desc.colorTargets.size() <= kMaxColorAttachments);
    if (!vs) {
        return {};
    }

    VkPipelineShaderStageCreateInfo stages[2] = {};
    u32 stageCount = 0;
    stages[stageCount].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[stageCount].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[stageCount].module = vs->module;
    stages[stageCount].pName = vs->entry;
    ++stageCount;
    if (fs) {
        stages[stageCount].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[stageCount].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[stageCount].module = fs->module;
        stages[stageCount].pName = fs->entry;
        ++stageCount;
    }

    VkVertexInputBindingDescription bindings[kMaxVertexBindings];
    VkVertexInputAttributeDescription attrs[kMaxVertexAttributes];
    for (usize i = 0; i < desc.vertexBindings.size(); ++i) {
        bindings[i].binding = static_cast<u32>(i);
        bindings[i].stride = desc.vertexBindings[i].stride;
        bindings[i].inputRate =
            desc.vertexBindings[i].perInstance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
    }
    for (usize i = 0; i < desc.vertexAttributes.size(); ++i) {
        const VertexAttribute& a = desc.vertexAttributes[i];
        attrs[i].location = a.location;
        attrs[i].binding = a.binding;
        attrs[i].format = toVkFormat(a.format);
        attrs[i].offset = a.offset;
    }
    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = static_cast<u32>(desc.vertexBindings.size());
    vi.pVertexBindingDescriptions = bindings;
    vi.vertexAttributeDescriptionCount = static_cast<u32>(desc.vertexAttributes.size());
    vi.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = toVk(desc.topology);

    VkPipelineViewportStateCreateInfo vp{};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = toVk(desc.cullMode);
    // Viewport lat Y (height am) de giu clip space Y-up nhu Metal/GL -> front face giu nguyen.
    rs.frontFace = desc.frontFace == FrontFace::CCW ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = toVkSamples(desc.sampleCount);
    ms.alphaToCoverageEnable = desc.alphaToCoverage && desc.sampleCount > 1 ? VK_TRUE : VK_FALSE;

    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    const bool hasDepth = desc.depthStencil.format != Format::Undefined;
    ds.depthTestEnable = hasDepth && desc.depthStencil.depthTest ? VK_TRUE : VK_FALSE;
    ds.depthWriteEnable = hasDepth && desc.depthStencil.depthWrite ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = toVk(desc.depthStencil.depthCompare);

    VkPipelineColorBlendAttachmentState blends[kMaxColorAttachments] = {};
    for (usize i = 0; i < desc.colorTargets.size(); ++i) {
        const ColorTargetState& c = desc.colorTargets[i];
        blends[i].blendEnable = c.blendEnable ? VK_TRUE : VK_FALSE;
        blends[i].srcColorBlendFactor = toVk(c.srcColor);
        blends[i].dstColorBlendFactor = toVk(c.dstColor);
        blends[i].colorBlendOp = toVk(c.colorOp);
        blends[i].srcAlphaBlendFactor = toVk(c.srcAlpha);
        blends[i].dstAlphaBlendFactor = toVk(c.dstAlpha);
        blends[i].alphaBlendOp = toVk(c.alphaOp);
        blends[i].colorWriteMask = c.writeMask;
    }
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = static_cast<u32>(desc.colorTargets.size());
    cb.pAttachments = blends;

    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dsi{};
    dsi.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dsi.dynamicStateCount = 2;
    dsi.pDynamicStates = dyn;

    // Render pass tuong thich: chi can format + sample count khop (load/store/layout khong anh huong).
    RenderPassKey key{};
    std::memset(static_cast<void*>(&key), 0, sizeof(key));
    key.colorCount = static_cast<u32>(desc.colorTargets.size());
    for (u32 i = 0; i < key.colorCount; ++i) {
        key.colors[i].format = toVkFormat(desc.colorTargets[i].format);
        key.colors[i].load = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        key.colors[i].store = VK_ATTACHMENT_STORE_OP_STORE;
        key.colors[i].initial = VK_IMAGE_LAYOUT_UNDEFINED;
        key.colors[i].final = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        key.colors[i].samples = desc.sampleCount;
        key.colors[i].hasResolve = desc.sampleCount > 1 ? 1u : 0u;
    }
    if (hasDepth) {
        key.hasDepth = 1;
        key.stencil = formatHasStencil(desc.depthStencil.format) ? 1u : 0u;
        key.depth.format = toVkFormat(desc.depthStencil.format);
        key.depth.load = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        key.depth.store = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        key.depth.initial = VK_IMAGE_LAYOUT_UNDEFINED;
        key.depth.final = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        key.depth.samples = desc.sampleCount;
    }
    VkRenderPass compat = getRenderPass(key);

    PipelineRes p;
    p.layout = createPipelineLayout(desc.bindGroupLayouts);
    if (!p.layout) {
        return {};
    }
    VkGraphicsPipelineCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.stageCount = stageCount;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dsi;
    ci.layout = p.layout;
    ci.renderPass = compat;
    ci.subpass = desc.subpassIndex;
    const VkResult r = (m_pipelineCacheDirtyFrame = m_frameIndex, vkCreateGraphicsPipelines(m_device, m_pipelineCache, 1, &ci, nullptr, &p.pipeline));
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vkCreateGraphicsPipelines(%s): %s", desc.debugName ? desc.debugName : "?", resultName(r));
        vkDestroyPipelineLayout(m_device, p.layout, nullptr);
        return {};
    }
    setDebugName(VK_OBJECT_TYPE_PIPELINE, handleToU64(p.pipeline), desc.debugName);
    ++m_stats.pipelines;
    return m_pipelines.insert(p);
}

PipelineHandle VulkanDevice::createComputePipeline(const ComputePipelineDesc& desc) {
    const ShaderRes* cs = m_shaders.get(desc.compute);
    TE_ASSERT(cs, "compute pipeline can compute shader");
    if (!cs) {
        return {};
    }
    PipelineRes p;
    p.bindPoint = VK_PIPELINE_BIND_POINT_COMPUTE;
    p.layout = createPipelineLayout(desc.bindGroupLayouts);
    if (!p.layout) {
        return {};
    }
    VkComputePipelineCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = cs->module;
    ci.stage.pName = cs->entry;
    ci.layout = p.layout;
    const VkResult r = (m_pipelineCacheDirtyFrame = m_frameIndex, vkCreateComputePipelines(m_device, m_pipelineCache, 1, &ci, nullptr, &p.pipeline));
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vkCreateComputePipelines(%s): %s", desc.debugName ? desc.debugName : "?", resultName(r));
        vkDestroyPipelineLayout(m_device, p.layout, nullptr);
        return {};
    }
    setDebugName(VK_OBJECT_TYPE_PIPELINE, handleToU64(p.pipeline), desc.debugName);
    ++m_stats.pipelines;
    return m_pipelines.insert(p);
}

void VulkanDevice::destroyPipeline(PipelineHandle h) {
    if (PipelineRes* p = m_pipelines.get(h)) {
        pushGarbage(Garbage::Kind::Pipeline, handleToU64(p->pipeline));
        pushGarbage(Garbage::Kind::PipelineLayout, handleToU64(p->layout));
        --m_stats.pipelines;
        m_pipelines.erase(h);
    }
}

// ---------------------------------------------------------------------------
// Bind group layout / bind group
// ---------------------------------------------------------------------------
BindGroupLayoutHandle VulkanDevice::createBindGroupLayout(const BindGroupLayoutDesc& desc) {
    Vector<VkDescriptorSetLayoutBinding> bindings(systemAllocator(), MemTag::Rhi);
    bindings.reserve(desc.entries.size());
    LayoutRes l;
    for (const BindGroupLayoutEntry& e : desc.entries) {
        VkDescriptorSetLayoutBinding b{};
        b.binding = e.binding;
        b.descriptorType = toVk(e.type);
        b.descriptorCount = e.count ? e.count : 1u;
        b.stageFlags = stageMaskToVk(e.stages);
        bindings.pushBack(b);
        l.entries.pushBack(e);
        if (e.type == BindingType::UniformBufferDynamic) {
            l.dynamicCount += b.descriptorCount;
        }
    }
    VkDescriptorSetLayoutCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    ci.bindingCount = static_cast<u32>(bindings.size());
    ci.pBindings = bindings.data();
    TE_VK_CHECK(vkCreateDescriptorSetLayout(m_device, &ci, nullptr, &l.layout));
    setDebugName(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, handleToU64(l.layout), desc.debugName);
    return m_layouts.emplace(static_cast<LayoutRes&&>(l));
}

void VulkanDevice::destroyBindGroupLayout(BindGroupLayoutHandle h) {
    if (LayoutRes* l = m_layouts.get(h)) {
        pushGarbage(Garbage::Kind::DescriptorSetLayout, handleToU64(l->layout));
        m_layouts.erase(h);
    }
}

BindGroupHandle VulkanDevice::createBindGroup(const BindGroupDesc& desc) {
    const LayoutRes* l = m_layouts.get(desc.layout);
    TE_ASSERT(l, "bind group layout khong hop le");
    if (!l) {
        return {};
    }
    GroupRes g;
    g.dynamicCount = l->dynamicCount;
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = m_descPool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &l->layout;
    const VkResult r = vkAllocateDescriptorSets(m_device, &ai, &g.set);
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vkAllocateDescriptorSets: %s (pool day?)", resultName(r));
        return {};
    }
    setDebugName(VK_OBJECT_TYPE_DESCRIPTOR_SET, handleToU64(g.set), desc.debugName);

    constexpr u32 kMaxWrites = 32;
    VkWriteDescriptorSet writes[kMaxWrites];
    VkDescriptorBufferInfo bufInfos[kMaxWrites];
    VkDescriptorImageInfo imgInfos[kMaxWrites];
    u32 n = 0;
    for (const BindGroupEntry& e : desc.entries) {
        if (n >= kMaxWrites) {
            TE_ASSERT(false, "qua nhieu entry trong bind group");
            break;
        }
        const BindGroupLayoutEntry* le = nullptr;
        for (const BindGroupLayoutEntry& x : l->entries) {
            if (x.binding == e.binding) {
                le = &x;
            }
        }
        TE_ASSERT(le, "binding khong co trong layout");
        if (!le) {
            continue;
        }
        VkWriteDescriptorSet& w = writes[n];
        w = {};
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = g.set;
        w.dstBinding = e.binding;
        w.descriptorCount = 1;
        w.descriptorType = toVk(le->type);
        switch (le->type) {
        case BindingType::UniformBuffer:
        case BindingType::UniformBufferDynamic:
        case BindingType::StorageBuffer: {
            const BufferRes* b = m_buffers.get(e.buffer);
            TE_ASSERT(b, "bind group: buffer khong hop le");
            if (!b) {
                continue;
            }
            bufInfos[n] = {b->buffer, e.bufferOffset, e.bufferRange ? e.bufferRange : VK_WHOLE_SIZE};
            w.pBufferInfo = &bufInfos[n];
            break;
        }
        case BindingType::SampledTexture:
        case BindingType::InputAttachment: {
            const TextureRes* t = m_textures.get(e.texture);
            TE_ASSERT(t, "bind group: texture khong hop le");
            if (!t) {
                continue;
            }
            const bool depth = isDepthFormat(t->desc.format);
            imgInfos[n] = {VK_NULL_HANDLE, t->view,
                           depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            w.pImageInfo = &imgInfos[n];
            break;
        }
        case BindingType::Sampler: {
            const SamplerRes* s = m_samplers.get(e.sampler);
            TE_ASSERT(s, "bind group: sampler khong hop le");
            if (!s) {
                continue;
            }
            imgInfos[n] = {s->sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
            w.pImageInfo = &imgInfos[n];
            break;
        }
        }
        ++n;
    }
    if (n) {
        vkUpdateDescriptorSets(m_device, n, writes, 0, nullptr);
    }
    ++m_stats.bindGroups;
    return m_groups.insert(g);
}

void VulkanDevice::destroyBindGroup(BindGroupHandle h) {
    if (GroupRes* g = m_groups.get(h)) {
        pushGarbage(Garbage::Kind::DescriptorSet, handleToU64(g->set));
        --m_stats.bindGroups;
        m_groups.erase(h);
    }
}

} // namespace te::rhi::vk
