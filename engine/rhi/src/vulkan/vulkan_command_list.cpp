// VulkanCommandList: ghi lenh vao VkCommandBuffer cua frame hien tai.
#include "vulkan_device.h"

#include <cstring>

namespace te::rhi::vk {

void VulkanCommandList::begin() {
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    TE_VK_CHECK(vkBeginCommandBuffer(m_cb, &bi));
    m_inPass = false;
    m_hasPipeline = false;
    m_pipelineLayout = VK_NULL_HANDLE;
}

void VulkanCommandList::end() {
    TE_ASSERT(!m_inPass, "submit khi render pass chua endRenderPass");
    TE_VK_CHECK(vkEndCommandBuffer(m_cb));
}

void VulkanCommandList::beginRenderPass(const RenderPassDesc& desc) {
    TE_ASSERT(!m_inPass, "beginRenderPass long nhau");
    TE_ASSERT(desc.colors.size() <= kMaxColorAttachments);
    RenderPassKey key{};
    std::memset(static_cast<void*>(&key), 0, sizeof(key));
    FramebufferKey fbKey{};
    std::memset(static_cast<void*>(&fbKey), 0, sizeof(fbKey));
    VkClearValue clears[kMaxAttachments] = {};
    u32 w = 0, h = 0; // lay tu attachment (desc.width/height chi la goi y; swapchain co the da xoay)
    m_passTransform = SurfaceTransform::Identity;

    key.colorCount = static_cast<u32>(desc.colors.size());
    for (u32 i = 0; i < key.colorCount; ++i) {
        const ColorAttachment& ca = desc.colors[i];
        TextureRes* t = m_dev.m_textures.get(ca.texture);
        TE_ASSERT(t, "color attachment khong hop le");
        if (!t) {
            return;
        }
        AttachmentKey& k = key.colors[i];
        k.format = t->vkFormat;
        k.load = toVk(ca.load);
        k.store = toVk(ca.store);
        k.samples = t->desc.sampleCount;
        k.initial = ca.load == LoadOp::Load ? t->layout : VK_IMAGE_LAYOUT_UNDEFINED;
        TextureRes* storeTarget = t;
        if (t->desc.sampleCount > 1) {
            TextureRes* rt = m_dev.m_textures.get(ca.resolveTexture);
            TE_ASSERT(rt, "MSAA color attachment can resolveTexture");
            if (!rt) {
                return;
            }
            k.hasResolve = 1;
            storeTarget = rt;
        }
        if (storeTarget->swapchain) {
            k.final = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            m_passTransform = m_dev.m_transform;
        } else if (has(storeTarget->desc.usage, TextureUsage::Sampled) ||
                   has(storeTarget->desc.usage, TextureUsage::InputAttachment)) {
            k.final = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        } else {
            k.final = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        clears[fbKey.viewCount].color = {{ca.clear.color[0], ca.clear.color[1], ca.clear.color[2], ca.clear.color[3]}};
        fbKey.views[fbKey.viewCount++] = t->view;
        if (k.hasResolve) {
            fbKey.views[fbKey.viewCount++] = storeTarget->view;
        }
        // Cap nhat layout theo thu tu record
        t->layout = k.hasResolve ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : k.final;
        if (k.hasResolve) {
            storeTarget->layout = k.final;
        }
        if (!w) {
            w = t->desc.width;
            h = t->desc.height;
        }
    }
    if (desc.depth.texture.isValid()) {
        TextureRes* t = m_dev.m_textures.get(desc.depth.texture);
        TE_ASSERT(t, "depth attachment khong hop le");
        if (!t) {
            return;
        }
        key.hasDepth = 1;
        key.stencil = formatHasStencil(t->desc.format) ? 1u : 0u;
        AttachmentKey& k = key.depth;
        k.format = t->vkFormat;
        k.load = toVk(desc.depth.load);
        k.store = toVk(desc.depth.store);
        k.samples = t->desc.sampleCount;
        k.initial = desc.depth.load == LoadOp::Load ? t->layout : VK_IMAGE_LAYOUT_UNDEFINED;
        k.final = has(t->desc.usage, TextureUsage::Sampled) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                                            : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        clears[fbKey.viewCount].depthStencil = {desc.depth.clear.depth, desc.depth.clear.stencil};
        fbKey.views[fbKey.viewCount++] = t->view;
        t->layout = k.final;
        if (!w) {
            w = t->desc.width;
            h = t->desc.height;
        }
    }
    if (!w) {
        w = desc.width;
        h = desc.height;
    }
    TE_ASSERT(w > 0 && h > 0, "render pass khong co attachment");
    m_passPhysW = w;
    m_passPhysH = h;

    VkRenderPass rp = m_dev.getRenderPass(key);
    fbKey.pass = rp;
    fbKey.width = w;
    fbKey.height = h;
    VkFramebuffer fb = m_dev.getFramebuffer(fbKey);

    VkRenderPassBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    bi.renderPass = rp;
    bi.framebuffer = fb;
    bi.renderArea = {{0, 0}, {w, h}};
    bi.clearValueCount = fbKey.viewCount;
    bi.pClearValues = clears;
    vkCmdBeginRenderPass(m_cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
    m_inPass = true;
    ++m_dev.m_stats.renderPasses;
    // Viewport/scissor mac dinh full target theo toa do logic (rotateRect doi sang toa do that)
    const bool swapped = m_passTransform == SurfaceTransform::Rotate90 || m_passTransform == SurfaceTransform::Rotate270;
    const u32 lw = swapped ? h : w, lh = swapped ? w : h;
    setViewport(0.0f, 0.0f, static_cast<f32>(lw), static_cast<f32>(lh), 0.0f, 1.0f);
    setScissor(0, 0, lw, lh);
}

void VulkanCommandList::nextSubpass() {
    TE_ASSERT(m_inPass);
    vkCmdNextSubpass(m_cb, VK_SUBPASS_CONTENTS_INLINE);
}

void VulkanCommandList::endRenderPass() {
    TE_ASSERT(m_inPass, "endRenderPass khi khong co pass");
    vkCmdEndRenderPass(m_cb);
    m_inPass = false;
}

// Pixel logic (px, py) trong cua so W x H -> pixel image that (PW x PH):
//   R90 (xoay thuan chieu kim dong ho): (PW - py, px); R270: (py, PH - px); R180: (PW - px, PH - py).
void VulkanCommandList::rotateRect(f32& x, f32& y, f32& w, f32& h) const {
    const f32 pw = static_cast<f32>(m_passPhysW), ph = static_cast<f32>(m_passPhysH);
    switch (m_passTransform) {
    case SurfaceTransform::Rotate90: { // H logic = pw
        const f32 nx = pw - y - h, ny = x, nw = h, nh = w;
        x = nx; y = ny; w = nw; h = nh;
        break;
    }
    case SurfaceTransform::Rotate270: { // W logic = ph
        const f32 nx = y, ny = ph - x - w, nw = h, nh = w;
        x = nx; y = ny; w = nw; h = nh;
        break;
    }
    case SurfaceTransform::Rotate180:
        x = pw - x - w;
        y = ph - y - h;
        break;
    default: break;
    }
}

void VulkanCommandList::setViewport(f32 x, f32 y, f32 w, f32 h, f32 minDepth, f32 maxDepth) {
    rotateRect(x, y, w, h);
    // Lat Y (VK_KHR_maintenance1, core 1.1): clip space Y-up giong Metal/GL, khong can sua ma tran.
    VkViewport vp{x, y + h, w, -h, minDepth, maxDepth};
    vkCmdSetViewport(m_cb, 0, 1, &vp);
}

void VulkanCommandList::setScissor(i32 x, i32 y, u32 w, u32 h) {
    if (m_passTransform != SurfaceTransform::Identity) {
        f32 fx = static_cast<f32>(x), fy = static_cast<f32>(y), fw = static_cast<f32>(w), fh = static_cast<f32>(h);
        rotateRect(fx, fy, fw, fh);
        x = static_cast<i32>(fx);
        y = static_cast<i32>(fy);
        w = static_cast<u32>(fw);
        h = static_cast<u32>(fh);
    }
    VkRect2D sc{{x, y}, {w, h}};
    vkCmdSetScissor(m_cb, 0, 1, &sc);
}

void VulkanCommandList::setPipeline(PipelineHandle pipeline) {
    const PipelineRes* p = m_dev.m_pipelines.get(pipeline);
    TE_ASSERT(p, "setPipeline: pipeline khong hop le");
    if (!p) {
        return;
    }
    vkCmdBindPipeline(m_cb, p->bindPoint, p->pipeline);
    m_pipelineLayout = p->layout;
    m_bindPoint = p->bindPoint;
    m_hasPipeline = true;
}

void VulkanCommandList::setBindGroup(u32 set, BindGroupHandle group, Span<const u32> dynamicOffsets) {
    TE_ASSERT(set < kMaxBindGroups);
    TE_ASSERT(m_hasPipeline, "setBindGroup truoc setPipeline");
    const GroupRes* g = m_dev.m_groups.get(group);
    TE_ASSERT(g, "setBindGroup: bind group khong hop le");
    if (!g || !m_hasPipeline) {
        return;
    }
    TE_ASSERT(dynamicOffsets.size() == g->dynamicCount, "so dynamic offset khong khop layout");
    vkCmdBindDescriptorSets(m_cb, m_bindPoint, m_pipelineLayout, set, 1, &g->set,
                            static_cast<u32>(dynamicOffsets.size()), dynamicOffsets.data());
}

void VulkanCommandList::setVertexBuffer(u32 slot, BufferHandle buffer, u64 offset) {
    const BufferRes* b = m_dev.m_buffers.get(buffer);
    TE_ASSERT(b, "setVertexBuffer: buffer khong hop le");
    if (!b) {
        return;
    }
    const VkDeviceSize off = offset;
    vkCmdBindVertexBuffers(m_cb, slot, 1, &b->buffer, &off);
}

void VulkanCommandList::setIndexBuffer(BufferHandle buffer, IndexFormat format, u64 offset) {
    const BufferRes* b = m_dev.m_buffers.get(buffer);
    TE_ASSERT(b, "setIndexBuffer: buffer khong hop le");
    if (!b) {
        return;
    }
    vkCmdBindIndexBuffer(m_cb, b->buffer, offset, format == IndexFormat::U16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
}

void VulkanCommandList::draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) {
    TE_ASSERT(m_inPass && m_hasPipeline, "draw ngoai render pass / chua setPipeline");
    vkCmdDraw(m_cb, vertexCount, instanceCount, firstVertex, firstInstance);
    ++m_dev.m_stats.drawCalls;
}

void VulkanCommandList::drawIndexed(u32 indexCount, u32 instanceCount, u32 firstIndex, i32 vertexOffset,
                                    u32 firstInstance) {
    TE_ASSERT(m_inPass && m_hasPipeline, "drawIndexed ngoai render pass / chua setPipeline");
    vkCmdDrawIndexed(m_cb, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
    ++m_dev.m_stats.drawCalls;
}

void VulkanCommandList::drawIndexedIndirect(BufferHandle args, u64 offset, u32 drawCount, u32 stride) {
    TE_ASSERT(m_inPass && m_hasPipeline);
    const BufferRes* b = m_dev.m_buffers.get(args);
    TE_ASSERT(b, "drawIndexedIndirect: buffer khong hop le");
    if (!b) {
        return;
    }
    if (m_dev.m_caps.indirectDraw) {
        vkCmdDrawIndexedIndirect(m_cb, b->buffer, offset, drawCount, stride);
    } else {
        for (u32 i = 0; i < drawCount; ++i) {
            vkCmdDrawIndexedIndirect(m_cb, b->buffer, offset + static_cast<u64>(i) * stride, 1, stride);
        }
    }
    m_dev.m_stats.drawCalls += drawCount;
}

void VulkanCommandList::dispatch(u32 x, u32 y, u32 z) {
    TE_ASSERT(!m_inPass, "dispatch trong render pass");
    TE_ASSERT(m_hasPipeline && m_bindPoint == VK_PIPELINE_BIND_POINT_COMPUTE, "dispatch can compute pipeline");
    vkCmdDispatch(m_cb, x, y, z);
    ++m_dev.m_stats.dispatches;
}

void VulkanCommandList::copyBuffer(BufferHandle src, u64 srcOffset, BufferHandle dst, u64 dstOffset, u64 size) {
    TE_ASSERT(!m_inPass, "copyBuffer trong render pass");
    const BufferRes* s = m_dev.m_buffers.get(src);
    const BufferRes* d = m_dev.m_buffers.get(dst);
    TE_ASSERT(s && d, "copyBuffer: buffer khong hop le");
    if (!s || !d) {
        return;
    }
    VkBufferCopy region{srcOffset, dstOffset, size};
    vkCmdCopyBuffer(m_cb, s->buffer, d->buffer, 1, &region);
    // Bao thu: transfer -> moi doc sau do
    VkBufferMemoryBarrier bar{};
    bar.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    bar.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT |
                        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    bar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bar.buffer = d->buffer;
    bar.offset = dstOffset;
    bar.size = size;
    vkCmdPipelineBarrier(m_cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                             VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                         0, 0, nullptr, 1, &bar, 0, nullptr);
}

void VulkanCommandList::copyBufferToTexture(BufferHandle src, u64 srcOffset, TextureHandle dst, u32 mip, u32 layer) {
    TE_ASSERT(!m_inPass, "copyBufferToTexture trong render pass");
    const BufferRes* s = m_dev.m_buffers.get(src);
    TextureRes* t = m_dev.m_textures.get(dst);
    TE_ASSERT(s && t, "copyBufferToTexture: resource khong hop le");
    if (!s || !t) {
        return;
    }
    m_dev.transitionImage(m_cb, *t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_READ_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    const u32 mw = t->desc.width >> mip ? t->desc.width >> mip : 1u;
    const u32 mh = t->desc.height >> mip ? t->desc.height >> mip : 1u;
    VkBufferImageCopy region{};
    region.bufferOffset = srcOffset;
    region.imageSubresource = {t->aspect, mip, layer, 1};
    region.imageExtent = {mw, mh, 1};
    vkCmdCopyBufferToImage(m_cb, s->buffer, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    // Ve lai SHADER_READ_ONLY sau moi lan copy. Hop le khi upload tung mip lien tiep (chi them barrier nho).
    m_dev.transitionImage(m_cb, *t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT,
                          VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                          VK_ACCESS_SHADER_READ_BIT);
}

void VulkanCommandList::writeTimestamp(u32 index) {
    FrameCtx& f = m_dev.frame();
    if (!f.tsPool || index >= kMaxGpuTimestamps) {
        return;
    }
    vkCmdWriteTimestamp(m_cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, f.tsPool, index);
    if (index + 1 > f.tsCount) {
        f.tsCount = index + 1;
    }
}

void VulkanCommandList::pushDebugGroup(const char* name) {
    if (m_dev.m_hasDebugUtils && vkCmdBeginDebugUtilsLabelEXT) {
        VkDebugUtilsLabelEXT l{};
        l.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
        l.pLabelName = name;
        vkCmdBeginDebugUtilsLabelEXT(m_cb, &l);
    }
}

void VulkanCommandList::popDebugGroup() {
    if (m_dev.m_hasDebugUtils && vkCmdEndDebugUtilsLabelEXT) {
        vkCmdEndDebugUtilsLabelEXT(m_cb);
    }
}

} // namespace te::rhi::vk
