#include "metal_common.h"

namespace te::rhi::mtl {

void MetalCommandList::begin(id<MTLCommandBuffer> cb) {
    m_cb = cb;
    m_render = nil;
    m_blit = nil;
    m_compute = nil;
    m_pso = nullptr;
    m_indexBuffer = nil;
    m_inPass = false;
}

void MetalCommandList::end() {
    TE_ASSERT(!m_inPass, "submit khi render pass con mo");
    endEncoders();
}

void MetalCommandList::endEncoders() {
    if (m_render) {
        [m_render endEncoding];
        m_render = nil;
    }
    if (m_blit) {
        [m_blit endEncoding];
        m_blit = nil;
    }
    if (m_compute) {
        [m_compute endEncoding];
        m_compute = nil;
    }
}

id<MTLBlitCommandEncoder> MetalCommandList::blitEncoder() {
    TE_ASSERT(!m_inPass, "copy trong render pass");
    if (!m_blit) {
        endEncoders();
        m_blit = [m_cb blitCommandEncoder];
    }
    return m_blit;
}

id<MTLComputeCommandEncoder> MetalCommandList::computeEncoder() {
    TE_ASSERT(!m_inPass, "compute trong render pass");
    if (!m_compute) {
        endEncoders();
        m_compute = [m_cb computeCommandEncoder];
    }
    return m_compute;
}

// ---------------------------------------------------------------------------
// Render pass
// ---------------------------------------------------------------------------
void MetalCommandList::beginRenderPass(const RenderPassDesc& desc) {
    @autoreleasepool {
        TE_ASSERT(!m_inPass, "beginRenderPass long nhau");
        endEncoders();
        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        u32 i = 0;
        m_passWidth = desc.width;
        m_passHeight = desc.height;
        for (const ColorAttachment& ca : desc.colors) {
            TE_ASSERT(i < kMaxColorAttachments);
            const TextureRes* t = m_dev.m_textures.get(ca.texture);
            TE_ASSERT(t && t->texture, "color attachment khong hop le");
            if (!t || !t->texture) {
                return;
            }
            MTLRenderPassColorAttachmentDescriptor* a = rp.colorAttachments[i++];
            a.texture = t->texture;
            a.level = ca.mipLevel;
            a.slice = ca.arrayLayer;
            a.loadAction = toMtl(ca.load);
            a.storeAction = toMtl(ca.store);
            a.clearColor = MTLClearColorMake(static_cast<double>(ca.clear.color[0]), static_cast<double>(ca.clear.color[1]),
                                             static_cast<double>(ca.clear.color[2]), static_cast<double>(ca.clear.color[3]));
            if (ca.resolveTexture.isValid()) {
                const TextureRes* r = m_dev.m_textures.get(ca.resolveTexture);
                if (r && r->texture) {
                    a.resolveTexture = r->texture;
                    a.storeAction = ca.store == StoreOp::Store ? MTLStoreActionStoreAndMultisampleResolve
                                                               : MTLStoreActionMultisampleResolve;
                }
            }
            if (!m_passWidth) {
                m_passWidth = static_cast<u32>(t->texture.width >> ca.mipLevel);
                m_passHeight = static_cast<u32>(t->texture.height >> ca.mipLevel);
            }
        }
        if (desc.depth.texture.isValid()) {
            const TextureRes* d = m_dev.m_textures.get(desc.depth.texture);
            TE_ASSERT(d && d->texture, "depth attachment khong hop le");
            if (d && d->texture) {
                rp.depthAttachment.texture = d->texture;
                rp.depthAttachment.loadAction = toMtl(desc.depth.load);
                rp.depthAttachment.storeAction = toMtl(desc.depth.store);
                rp.depthAttachment.clearDepth = static_cast<double>(desc.depth.clear.depth);
                if (formatHasStencil(d->desc.format)) {
                    rp.stencilAttachment.texture = d->texture;
                    rp.stencilAttachment.loadAction = toMtl(desc.depth.load);
                    rp.stencilAttachment.storeAction = toMtl(desc.depth.store);
                    rp.stencilAttachment.clearStencil = desc.depth.clear.stencil;
                }
                if (!m_passWidth) {
                    m_passWidth = static_cast<u32>(d->texture.width);
                    m_passHeight = static_cast<u32>(d->texture.height);
                }
            }
        }
        m_render = [m_cb renderCommandEncoderWithDescriptor:rp];
        if (desc.debugName) {
            m_render.label = nsString(desc.debugName);
        }
        m_inPass = true;
        m_pso = nullptr;
        setViewport(0, 0, static_cast<f32>(m_passWidth), static_cast<f32>(m_passHeight), 0.0f, 1.0f);
        setScissor(0, 0, m_passWidth, m_passHeight);
        ++m_dev.m_stats.renderPasses;
    }
}

void MetalCommandList::nextSubpass() {
    // Phase 1: tile shading / programmable blending. Hien tai 1 subpass.
}

void MetalCommandList::endRenderPass() {
    TE_ASSERT(m_inPass, "endRenderPass khi chua begin");
    if (m_render) {
        [m_render endEncoding];
        m_render = nil;
    }
    m_inPass = false;
    m_pso = nullptr;
}

// Metal: clip Y len tren (giong quy uoc RHI), goc framebuffer tren-trai -> khong can lat viewport nhu Vulkan.
void MetalCommandList::setViewport(f32 x, f32 y, f32 w, f32 h, f32 minDepth, f32 maxDepth) {
    if (!m_render) {
        return;
    }
    MTLViewport vp;
    vp.originX = static_cast<double>(x);
    vp.originY = static_cast<double>(y);
    vp.width = static_cast<double>(w);
    vp.height = static_cast<double>(h);
    vp.znear = static_cast<double>(minDepth);
    vp.zfar = static_cast<double>(maxDepth);
    [m_render setViewport:vp];
}

void MetalCommandList::setScissor(i32 x, i32 y, u32 w, u32 h) {
    if (!m_render) {
        return;
    }
    // Metal bat buoc scissor nam trong render target.
    i32 x0 = x < 0 ? 0 : x;
    i32 y0 = y < 0 ? 0 : y;
    i64 x1 = static_cast<i64>(x) + static_cast<i64>(w);
    i64 y1 = static_cast<i64>(y) + static_cast<i64>(h);
    if (x1 > static_cast<i64>(m_passWidth)) {
        x1 = static_cast<i64>(m_passWidth);
    }
    if (y1 > static_cast<i64>(m_passHeight)) {
        y1 = static_cast<i64>(m_passHeight);
    }
    MTLScissorRect r;
    r.x = static_cast<NSUInteger>(x0);
    r.y = static_cast<NSUInteger>(y0);
    r.width = x1 > x0 ? static_cast<NSUInteger>(x1 - x0) : 0;
    r.height = y1 > y0 ? static_cast<NSUInteger>(y1 - y0) : 0;
    [m_render setScissorRect:r];
}

void MetalCommandList::setPipeline(PipelineHandle pipeline) {
    PipelineRes* p = m_dev.m_pipelines.get(pipeline);
    TE_ASSERT(p, "setPipeline: pipeline khong hop le");
    if (!p) {
        return;
    }
    m_pso = p;
    if (p->isCompute) {
        [computeEncoder() setComputePipelineState:p->compute];
        return;
    }
    TE_ASSERT(m_inPass && m_render, "setPipeline render ngoai render pass");
    [m_render setRenderPipelineState:p->render];
    [m_render setDepthStencilState:p->depthStencil];
    [m_render setCullMode:p->cull];
    [m_render setFrontFacingWinding:p->winding];
}

void MetalCommandList::bindBuffer(u32 stage, u8 slot, id<MTLBuffer> buf, u64 offset) {
    switch (stage) {
    case kStageVertex: [m_render setVertexBuffer:buf offset:static_cast<NSUInteger>(offset) atIndex:slot]; break;
    case kStageFragment: [m_render setFragmentBuffer:buf offset:static_cast<NSUInteger>(offset) atIndex:slot]; break;
    default: [m_compute setBuffer:buf offset:static_cast<NSUInteger>(offset) atIndex:slot]; break;
    }
}
void MetalCommandList::bindTexture(u32 stage, u8 slot, id<MTLTexture> tex) {
    switch (stage) {
    case kStageVertex: [m_render setVertexTexture:tex atIndex:slot]; break;
    case kStageFragment: [m_render setFragmentTexture:tex atIndex:slot]; break;
    default: [m_compute setTexture:tex atIndex:slot]; break;
    }
}
void MetalCommandList::bindSampler(u32 stage, u8 slot, id<MTLSamplerState> s) {
    switch (stage) {
    case kStageVertex: [m_render setVertexSamplerState:s atIndex:slot]; break;
    case kStageFragment: [m_render setFragmentSamplerState:s atIndex:slot]; break;
    default: [m_compute setSamplerState:s atIndex:slot]; break;
    }
}

void MetalCommandList::setBindGroup(u32 set, BindGroupHandle group, Span<const u32> dynamicOffsets) {
    TE_ASSERT(m_pso, "setBindGroup truoc setPipeline");
    TE_ASSERT(set < kMaxBindGroups);
    const GroupRes* g = m_dev.m_groups.get(group);
    TE_ASSERT(g, "setBindGroup: group khong hop le");
    if (!g || !m_pso || set >= kMaxBindGroups) {
        return;
    }
    TE_ASSERT(dynamicOffsets.size() == g->dynamicCount, "so dynamic offset khong khop layout");
    const u32 stageBegin = m_pso->isCompute ? kStageCompute : kStageVertex;
    const u32 stageEnd = m_pso->isCompute ? kStageCompute + 1 : kStageFragment + 1;
    for (const GroupEntry& ge : g->entries) {
        const BindGroupEntry& e = ge.entry;
        const u32 binding = e.binding;
        if (binding >= kMaxBindings) {
            continue;
        }
        switch (ge.type) {
        case BindingType::UniformBuffer:
        case BindingType::UniformBufferDynamic:
        case BindingType::StorageBuffer: {
            const BufferRes* b = m_dev.m_buffers.get(e.buffer);
            if (!b) {
                break;
            }
            u64 offset = e.bufferOffset;
            if (ge.type == BindingType::UniformBufferDynamic && ge.dynamicIndex < dynamicOffsets.size()) {
                offset += dynamicOffsets[ge.dynamicIndex];
            }
            for (u32 s = stageBegin; s < stageEnd; ++s) {
                const u8 slot = m_pso->slots[s].buffer[set][binding];
                if (slot != kNoSlot) {
                    bindBuffer(s, slot, b->buffer, offset);
                }
            }
            break;
        }
        case BindingType::SampledTexture:
        case BindingType::InputAttachment: {
            const TextureRes* t = m_dev.m_textures.get(e.texture);
            if (!t) {
                break;
            }
            for (u32 s = stageBegin; s < stageEnd; ++s) {
                const u8 slot = m_pso->slots[s].texture[set][binding];
                if (slot != kNoSlot) {
                    bindTexture(s, slot, t->texture);
                }
            }
            break;
        }
        case BindingType::Sampler: {
            const SamplerRes* sm = m_dev.m_samplers.get(e.sampler);
            if (!sm) {
                break;
            }
            for (u32 s = stageBegin; s < stageEnd; ++s) {
                const u8 slot = m_pso->slots[s].sampler[set][binding];
                if (slot != kNoSlot) {
                    bindSampler(s, slot, sm->sampler);
                }
            }
            break;
        }
        }
    }
}

void MetalCommandList::setVertexBuffer(u32 slot, BufferHandle buffer, u64 offset) {
    TE_ASSERT(m_render && slot < kMslMaxVertexBindings);
    const BufferRes* b = m_dev.m_buffers.get(buffer);
    TE_ASSERT(b, "setVertexBuffer: buffer khong hop le");
    if (!b || !m_render) {
        return;
    }
    [m_render setVertexBuffer:b->buffer offset:static_cast<NSUInteger>(offset) atIndex:kMslVertexBufferBase - slot];
}

void MetalCommandList::setIndexBuffer(BufferHandle buffer, IndexFormat format, u64 offset) {
    const BufferRes* b = m_dev.m_buffers.get(buffer);
    TE_ASSERT(b, "setIndexBuffer: buffer khong hop le");
    if (!b) {
        return;
    }
    m_indexBuffer = b->buffer;
    m_indexType = format == IndexFormat::U16 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32;
    m_indexSize = format == IndexFormat::U16 ? 2u : 4u;
    m_indexOffset = offset;
}

void MetalCommandList::draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) {
    TE_ASSERT(m_inPass && m_pso && m_render, "draw ngoai render pass / chua setPipeline");
    if (!m_render || !m_pso) {
        return;
    }
    [m_render drawPrimitives:m_pso->primitive
                 vertexStart:firstVertex
                 vertexCount:vertexCount
               instanceCount:instanceCount
                baseInstance:firstInstance];
    ++m_dev.m_stats.drawCalls;
}

void MetalCommandList::drawIndexed(u32 indexCount, u32 instanceCount, u32 firstIndex, i32 vertexOffset,
                                   u32 firstInstance) {
    TE_ASSERT(m_inPass && m_pso && m_render && m_indexBuffer, "drawIndexed: thieu pipeline/index buffer");
    if (!m_render || !m_pso || !m_indexBuffer) {
        return;
    }
    const NSUInteger off = static_cast<NSUInteger>(m_indexOffset + static_cast<u64>(firstIndex) * m_indexSize);
    [m_render drawIndexedPrimitives:m_pso->primitive
                         indexCount:indexCount
                          indexType:m_indexType
                        indexBuffer:m_indexBuffer
                  indexBufferOffset:off
                      instanceCount:instanceCount
                         baseVertex:vertexOffset
                       baseInstance:firstInstance];
    ++m_dev.m_stats.drawCalls;
}

void MetalCommandList::drawIndexedIndirect(BufferHandle args, u64 offset, u32 drawCount, u32 stride) {
    TE_ASSERT(m_inPass && m_pso && m_render && m_indexBuffer);
    const BufferRes* b = m_dev.m_buffers.get(args);
    TE_ASSERT(b, "drawIndexedIndirect: buffer khong hop le");
    if (!b || !m_render || !m_pso || !m_indexBuffer) {
        return;
    }
    // Metal khong co multi-draw indirect: lap tung lenh (layout args khop MTLDrawIndexedPrimitivesIndirectArguments).
    for (u32 i = 0; i < drawCount; ++i) {
        [m_render drawIndexedPrimitives:m_pso->primitive
                              indexType:m_indexType
                            indexBuffer:m_indexBuffer
                      indexBufferOffset:static_cast<NSUInteger>(m_indexOffset)
                         indirectBuffer:b->buffer
                   indirectBufferOffset:static_cast<NSUInteger>(offset + static_cast<u64>(i) * stride)];
    }
    m_dev.m_stats.drawCalls += drawCount;
}

void MetalCommandList::dispatch(u32 x, u32 y, u32 z) {
    TE_ASSERT(m_pso && m_pso->isCompute && m_compute, "dispatch: chua setPipeline compute");
    if (!m_pso || !m_compute) {
        return;
    }
    [m_compute dispatchThreadgroups:MTLSizeMake(x, y, z) threadsPerThreadgroup:m_pso->workgroup];
    ++m_dev.m_stats.dispatches;
}

void MetalCommandList::copyBuffer(BufferHandle src, u64 srcOffset, BufferHandle dst, u64 dstOffset, u64 size) {
    const BufferRes* s = m_dev.m_buffers.get(src);
    const BufferRes* d = m_dev.m_buffers.get(dst);
    TE_ASSERT(s && d, "copyBuffer: buffer khong hop le");
    if (!s || !d) {
        return;
    }
    [blitEncoder() copyFromBuffer:s->buffer
                     sourceOffset:static_cast<NSUInteger>(srcOffset)
                         toBuffer:d->buffer
                destinationOffset:static_cast<NSUInteger>(dstOffset)
                             size:static_cast<NSUInteger>(size)];
}

void MetalCommandList::copyBufferToTexture(BufferHandle src, u64 srcOffset, TextureHandle dst, u32 mip, u32 layer) {
    const BufferRes* s = m_dev.m_buffers.get(src);
    const TextureRes* t = m_dev.m_textures.get(dst);
    TE_ASSERT(s && t, "copyBufferToTexture: resource khong hop le");
    if (!s || !t) {
        return;
    }
    const u32 w = t->desc.width >> mip ? t->desc.width >> mip : 1u;
    const u32 h = t->desc.height >> mip ? t->desc.height >> mip : 1u;
    const u32 d = t->desc.type == TextureType::Tex3D ? (t->desc.depth >> mip ? t->desc.depth >> mip : 1u) : 1u;
    u32 bw, bh, blockBytes;
    formatBlockInfo(t->desc.format, bw, bh, blockBytes);
    const NSUInteger rowBytes = static_cast<NSUInteger>((w + bw - 1) / bw) * blockBytes;
    const NSUInteger imageBytes = rowBytes * ((h + bh - 1) / bh);
    [blitEncoder() copyFromBuffer:s->buffer
                     sourceOffset:static_cast<NSUInteger>(srcOffset)
                sourceBytesPerRow:rowBytes
              sourceBytesPerImage:imageBytes
                       sourceSize:MTLSizeMake(w, h, d)
                        toTexture:t->texture
                 destinationSlice:layer
                 destinationLevel:mip
                destinationOrigin:MTLOriginMake(0, 0, 0)];
}

void MetalCommandList::pushDebugGroup(const char* name) {
    NSString* s = nsString(name);
    if (m_render) {
        [m_render pushDebugGroup:s];
    } else if (m_compute) {
        [m_compute pushDebugGroup:s];
    } else if (m_blit) {
        [m_blit pushDebugGroup:s];
    } else {
        [m_cb pushDebugGroup:s];
    }
}

void MetalCommandList::popDebugGroup() {
    if (m_render) {
        [m_render popDebugGroup];
    } else if (m_compute) {
        [m_compute popDebugGroup];
    } else if (m_blit) {
        [m_blit popDebugGroup];
    } else {
        [m_cb popDebugGroup];
    }
}

} // namespace te::rhi::mtl
