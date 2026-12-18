#include "gles3_common.h"

#include <cmath>

namespace te::rhi::gl {

namespace {

GLint roundi(f32 v) { return static_cast<GLint>(std::lround(v)); }

// Mo ta attribute vertex -> glVertexAttrib*Pointer
struct AttribFormat {
    GLint comps = 4;
    GLenum type = GL_FLOAT;
    GLboolean normalized = GL_FALSE;
    bool integer = false;
};
AttribFormat attribFormat(Format f) {
    switch (f) {
    case Format::R32_FLOAT: return {1, GL_FLOAT, GL_FALSE, false};
    case Format::RG32_FLOAT: return {2, GL_FLOAT, GL_FALSE, false};
    case Format::RGB32_FLOAT: return {3, GL_FLOAT, GL_FALSE, false};
    case Format::RGBA32_FLOAT: return {4, GL_FLOAT, GL_FALSE, false};
    case Format::RG16_FLOAT: case Format::RG16_FLOAT_VERTEX: return {2, GL_HALF_FLOAT, GL_FALSE, false};
    case Format::RGBA16_FLOAT: return {4, GL_HALF_FLOAT, GL_FALSE, false};
    case Format::RG16_SNORM: return {2, GL_SHORT, GL_TRUE, false};
    case Format::RGBA16_SNORM: return {4, GL_SHORT, GL_TRUE, false};
    case Format::RGBA8_UNORM: return {4, GL_UNSIGNED_BYTE, GL_TRUE, false};
    case Format::RGBA8_SNORM: return {4, GL_BYTE, GL_TRUE, false};
    case Format::RGBA8_UINT: return {4, GL_UNSIGNED_BYTE, GL_FALSE, true};
    case Format::R8_UNORM: return {1, GL_UNSIGNED_BYTE, GL_TRUE, false};
    case Format::RG8_UNORM: return {2, GL_UNSIGNED_BYTE, GL_TRUE, false};
    case Format::RGB10A2_UNORM: return {4, GL_UNSIGNED_INT_2_10_10_10_REV, GL_TRUE, false};
    default: TE_ASSERT(false, "format vertex attribute khong ho tro"); return {};
    }
}

const void* offsetPtr(u64 off) { return reinterpret_cast<const void*>(static_cast<uintptr_t>(off)); }

} // namespace

void Gles3CommandList::resetFrame() {
    m_inPass = false;
    m_pipeline = {};
    m_pipelineDirty = m_bindingsDirty = m_vertexDirty = true;
    for (u32 i = 0; i < 4; ++i) {
        m_groups[i] = {};
        m_dynCount[i] = 0;
    }
}

// ---------------------------------------------------------------------------
// Render pass
// ---------------------------------------------------------------------------
void Gles3CommandList::invalidate(bool begin, const RenderPassDesc& desc) {
    GLenum atts[kMaxColorAttachments + 2];
    GLsizei n = 0;
    for (u32 i = 0; i < desc.colors.size() && i < kMaxColorAttachments; ++i) {
        const bool dont = begin ? desc.colors[i].load == LoadOp::DontCare : desc.colors[i].store == StoreOp::DontCare;
        if (dont) {
            atts[n++] = m_defaultFb ? GL_COLOR : GL_COLOR_ATTACHMENT0 + i;
        }
    }
    if (desc.depth.texture.isValid()) {
        const bool dont = begin ? desc.depth.load == LoadOp::DontCare : desc.depth.store == StoreOp::DontCare;
        if (dont) {
            atts[n++] = m_defaultFb ? GL_DEPTH : GL_DEPTH_ATTACHMENT;
        }
    }
    if (n) {
        m_dev.gl.glInvalidateFramebuffer(GL_FRAMEBUFFER, n, atts);
    }
}

void Gles3CommandList::beginRenderPass(const RenderPassDesc& desc) {
    TE_ASSERT(!m_inPass, "beginRenderPass long nhau");
    TE_ASSERT(desc.colors.size() <= kMaxColorAttachments);
    Funcs& gl = m_dev.gl;
    m_inPass = true;
    m_passDesc = desc;
    for (u32 i = 0; i < desc.colors.size() && i < kMaxColorAttachments; ++i) {
        m_passColors[i] = desc.colors[i];
    }
    m_passDesc.colors = Span<const ColorAttachment>(m_passColors, desc.colors.size());

    const TextureRes* first = desc.colors.empty() ? nullptr : m_dev.m_textures.get(desc.colors[0].texture);
    m_defaultFb = first && first->swapchain;
    m_bottomUp = m_defaultFb;
    if (first && !m_defaultFb && first->desc.sampleCount > 1 && desc.colors[0].resolveTexture.isValid()) {
        const TextureRes* rt = m_dev.m_textures.get(desc.colors[0].resolveTexture);
        m_bottomUp = rt && rt->swapchain;
    }
    u32 w = 0, h = 0;
    if (m_defaultFb) {
        TE_ASSERT(desc.colors.size() == 1, "swapchain chi 1 color attachment");
        m_passFbo = 0;
        gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
        w = m_dev.m_width;
        h = m_dev.m_height;
    } else {
        FboKey key;
        for (u32 i = 0; i < desc.colors.size(); ++i) {
            const TextureRes* t = m_dev.m_textures.get(desc.colors[i].texture);
            TE_ASSERT(t && !t->swapchain, "color attachment khong hop le");
            key.color[i] = t->id;
            key.rbMask |= t->renderbuffer ? (1u << i) : 0u;
            key.mip[i] = desc.colors[i].mipLevel;
            key.layer[i] = desc.colors[i].arrayLayer;
            if (!w) {
                w = t->desc.width >> desc.colors[i].mipLevel;
                h = t->desc.height >> desc.colors[i].mipLevel;
            }
        }
        key.colorCount = static_cast<u32>(desc.colors.size());
        if (desc.depth.texture.isValid()) {
            const TextureRes* t = m_dev.m_textures.get(desc.depth.texture);
            TE_ASSERT(t && !t->swapchain, "depth attachment khong hop le");
            key.depth = t->id;
            key.rbMask |= t->renderbuffer ? kFboDepthRbBit : 0u;
            if (!w) {
                w = t->desc.width;
                h = t->desc.height;
            }
        }
        m_passFbo = m_dev.getFramebuffer(key);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, m_passFbo);
    }
    if (!w) {
        w = desc.width;
        h = desc.height;
    }
    TE_ASSERT(w > 0 && h > 0, "render pass khong co attachment");
    m_passW = w;
    m_passH = h;
    w = w ? w : 1;
    h = h ? h : 1;

    // Clear/invalidate toan target: tat scissor-rect, bat mask
    gl.glScissor(0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h));
    gl.glViewport(0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h));
    invalidate(true, desc);
    gl.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl.glDepthMask(GL_TRUE);
    for (u32 i = 0; i < desc.colors.size(); ++i) {
        if (desc.colors[i].load == LoadOp::Clear) {
            gl.glClearBufferfv(GL_COLOR, static_cast<GLint>(i), desc.colors[i].clear.color);
        }
    }
    if (desc.depth.texture.isValid() && desc.depth.load == LoadOp::Clear) {
        const GLfloat d = desc.depth.clear.depth;
        gl.glClearBufferfv(GL_DEPTH, 0, &d);
    }
    m_pipelineDirty = m_bindingsDirty = m_vertexDirty = true;
    setViewport(0.0f, 0.0f, static_cast<f32>(m_passW), static_cast<f32>(m_passH), 0.0f, 1.0f);
    setScissor(0, 0, m_passW, m_passH);
    ++m_dev.m_stats.renderPasses;
}

void Gles3CommandList::nextSubpass() {
    TE_ASSERT(m_inPass);
    TE_LOG_WARN("gles", "nextSubpass: GLES3 khong co subpass (caps.subpassInput = false)");
}

void Gles3CommandList::endRenderPass() {
    TE_ASSERT(m_inPass, "endRenderPass khi khong co pass");
    Funcs& gl = m_dev.gl;
    // MSAA resolve: blit tung color attachment co resolveTexture (ES 3.0 khong resolve trong tile). Blit resolve khong
    // duoc lat Y (INVALID_OPERATION) nen pass resolve ra swapchain da ve theo huong swapchain (m_bottomUp).
    bool resolved = false;
    if (!m_defaultFb) {
        for (u32 i = 0; i < m_passDesc.colors.size(); ++i) {
            const ColorAttachment& ca = m_passDesc.colors[i];
            if (!ca.resolveTexture.isValid()) {
                continue;
            }
            const TextureRes* dst = m_dev.m_textures.get(ca.resolveTexture);
            TE_ASSERT(dst, "resolveTexture khong hop le");
            if (!dst) {
                continue;
            }
            GLuint dstFbo = 0;
            u32 dw = m_dev.m_width, dh = m_dev.m_height;
            if (!dst->swapchain) {
                FboKey k;
                k.color[0] = dst->id;
                k.colorCount = 1;
                dstFbo = m_dev.getFramebuffer(k);
                dw = dst->desc.width;
                dh = dst->desc.height;
            }
            const GLint sw = static_cast<GLint>(m_passW), sh = static_cast<GLint>(m_passH);
            const GLint tw = static_cast<GLint>(dw), th = static_cast<GLint>(dh);
            gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, m_passFbo);
            gl.glReadBuffer(GL_COLOR_ATTACHMENT0 + i);
            gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFbo);
            gl.glScissor(0, 0, static_cast<GLsizei>(dw), static_cast<GLsizei>(dh)); // blit chiu scissor test
            gl.glBlitFramebuffer(0, 0, sw, sh, 0, 0, tw, th, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            resolved = true;
        }
    }
    if (resolved) {
        gl.glBindFramebuffer(GL_FRAMEBUFFER, m_passFbo);
        gl.glReadBuffer(GL_COLOR_ATTACHMENT0);
    }
    invalidate(false, m_passDesc);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    m_inPass = false;
}

void Gles3CommandList::setViewport(f32 x, f32 y, f32 w, f32 h, f32 minDepth, f32 maxDepth) {
    const f32 gy = m_bottomUp ? static_cast<f32>(m_passH) - y - h : y;
    m_dev.gl.glViewport(roundi(x), roundi(gy), static_cast<GLsizei>(roundi(w)), static_cast<GLsizei>(roundi(h)));
    m_dev.gl.glDepthRangef(minDepth, maxDepth);
}

void Gles3CommandList::setScissor(i32 x, i32 y, u32 w, u32 h) {
    const i32 gy = m_bottomUp ? static_cast<i32>(m_passH) - y - static_cast<i32>(h) : y;
    m_dev.gl.glScissor(x, gy, static_cast<GLsizei>(w), static_cast<GLsizei>(h));
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
void Gles3CommandList::setPipeline(PipelineHandle pipeline) {
    if (m_pipeline == pipeline) {
        return;
    }
    m_pipeline = pipeline;
    m_pipelineDirty = m_bindingsDirty = m_vertexDirty = true;
}

void Gles3CommandList::setBindGroup(u32 set, BindGroupHandle group, Span<const u32> dynamicOffsets) {
    TE_ASSERT(set < 4);
    TE_ASSERT(m_pipeline.isValid(), "setBindGroup truoc setPipeline");
    TE_ASSERT(dynamicOffsets.size() <= 8);
    m_groups[set] = group;
    m_dynCount[set] = static_cast<u32>(dynamicOffsets.size());
    for (u32 i = 0; i < m_dynCount[set]; ++i) {
        m_dynOffsets[set][i] = dynamicOffsets[i];
    }
    m_bindingsDirty = true;
}

void Gles3CommandList::setVertexBuffer(u32 slot, BufferHandle buffer, u64 offset) {
    TE_ASSERT(slot < kMaxVertexBindings);
    m_vertexBuffers[slot] = buffer;
    m_vertexOffsets[slot] = offset;
    m_vertexDirty = true;
}

void Gles3CommandList::setIndexBuffer(BufferHandle buffer, IndexFormat format, u64 offset) {
    m_indexBuffer = buffer;
    m_indexType = format == IndexFormat::U16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
    m_indexSize = format == IndexFormat::U16 ? 2u : 4u;
    m_indexOffset = offset;
    const BufferRes* b = m_dev.m_buffers.get(buffer);
    m_dev.gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b ? b->id : 0);
}

void Gles3CommandList::applyPipelineState() {
    const PipelineRes* p = m_dev.m_pipelines.get(m_pipeline);
    TE_ASSERT(p, "pipeline khong hop le");
    Funcs& gl = m_dev.gl;
    ProgramRes& prog = m_dev.m_programs[p->program];
    gl.glUseProgram(prog.id);
    // FBO: lat Y trong shader (hang 0 = tren) va dao winding; default FB: giu nguyen (xem gles3_common.h).
    const f32 flip = m_bottomUp ? 1.0f : -1.0f;
    if (prog.flipLoc >= 0 && prog.flipCur != flip) {
        gl.glUniform1f(prog.flipLoc, flip);
        prog.flipCur = flip;
    }
    if (p->cull == CullMode::None) {
        gl.glDisable(GL_CULL_FACE);
    } else {
        gl.glEnable(GL_CULL_FACE);
        gl.glCullFace(p->cull == CullMode::Front ? GL_FRONT : GL_BACK);
    }
    bool ccw = p->front == FrontFace::CCW;
    if (!m_bottomUp) {
        ccw = !ccw;
    }
    gl.glFrontFace(ccw ? GL_CCW : GL_CW);
    if (p->depthTest) {
        gl.glEnable(GL_DEPTH_TEST);
        gl.glDepthFunc(p->depthFunc);
    } else {
        gl.glDisable(GL_DEPTH_TEST);
    }
    gl.glDepthMask(p->depthWrite ? GL_TRUE : GL_FALSE);
    if (p->blend) {
        gl.glEnable(GL_BLEND);
        gl.glBlendFuncSeparate(p->srcColor, p->dstColor, p->srcAlpha, p->dstAlpha);
        gl.glBlendEquationSeparate(p->colorOp, p->alphaOp);
    } else {
        gl.glDisable(GL_BLEND);
    }
    if (p->alphaToCoverage) {
        gl.glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    } else {
        gl.glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    }
    gl.glColorMask((p->writeMask & 1) ? GL_TRUE : GL_FALSE, (p->writeMask & 2) ? GL_TRUE : GL_FALSE,
                   (p->writeMask & 4) ? GL_TRUE : GL_FALSE, (p->writeMask & 8) ? GL_TRUE : GL_FALSE);
    m_pipelineDirty = false;
}

void Gles3CommandList::applyVertexState(i32 vertexOffset) {
    const PipelineRes* p = m_dev.m_pipelines.get(m_pipeline);
    Funcs& gl = m_dev.gl;
    u32 enabled = 0;
    for (u32 i = 0; i < p->attrCount; ++i) {
        const VertexAttribute& a = p->attrs[i];
        const VertexBinding& vb = p->bindings[a.binding];
        const BufferRes* buf = m_dev.m_buffers.get(m_vertexBuffers[a.binding]);
        TE_ASSERT(buf, "vertex buffer slot %u chua set", a.binding);
        if (!buf) {
            continue;
        }
        gl.glBindBuffer(GL_ARRAY_BUFFER, buf->id);
        const AttribFormat f = attribFormat(a.format);
        u64 off = m_vertexOffsets[a.binding] + a.offset;
        if (!vb.perInstance && vertexOffset != 0) { // ES 3.0 khong co BaseVertex: dich con tro
            off = static_cast<u64>(static_cast<i64>(off) + static_cast<i64>(vertexOffset) * vb.stride);
        }
        if (f.integer) {
            gl.glVertexAttribIPointer(a.location, f.comps, f.type, static_cast<GLsizei>(vb.stride), offsetPtr(off));
        } else {
            gl.glVertexAttribPointer(a.location, f.comps, f.type, f.normalized, static_cast<GLsizei>(vb.stride),
                                     offsetPtr(off));
        }
        gl.glVertexAttribDivisor(a.location, vb.perInstance ? 1u : 0u);
        enabled |= 1u << a.location;
    }
    for (u32 loc = 0; loc < kMaxVertexAttributes; ++loc) {
        const u32 bit = 1u << loc;
        if ((enabled & bit) && !(m_enabledAttribs & bit)) {
            gl.glEnableVertexAttribArray(loc);
        } else if (!(enabled & bit) && (m_enabledAttribs & bit)) {
            gl.glDisableVertexAttribArray(loc);
        }
    }
    m_enabledAttribs = enabled;
    m_vertexOffsetApplied = vertexOffset;
    m_vertexDirty = false;
}

void Gles3CommandList::applyBindings() {
    const PipelineRes* p = m_dev.m_pipelines.get(m_pipeline);
    const ProgramRes& prog = m_dev.m_programs[p->program];
    Funcs& gl = m_dev.gl;
    // UBO
    for (u32 i = 0; i < prog.uboCount; ++i) {
        const UboSlot& s = prog.ubos[i];
        const GroupRes* g = m_dev.m_groups.get(m_groups[s.set]);
        if (!g) {
            TE_LOG_WARN("gles", "Shader can UBO set %u binding %u nhung bind group chua set", s.set, s.binding);
            continue;
        }
        for (const GroupEntry& e : g->entries) {
            if (e.entry.binding != s.binding || !e.entry.buffer.isValid()) {
                continue;
            }
            const BufferRes* b = m_dev.m_buffers.get(e.entry.buffer);
            if (!b) {
                break;
            }
            u64 off = e.entry.bufferOffset;
            if (e.type == BindingType::UniformBufferDynamic && e.dynamicIndex < m_dynCount[s.set]) {
                off += m_dynOffsets[s.set][e.dynamicIndex];
            }
            u64 range = e.entry.bufferRange ? e.entry.bufferRange : b->desc.size - e.entry.bufferOffset;
            if (off + range > b->desc.size) {
                range = b->desc.size - off;
            }
            gl.glBindBufferRange(GL_UNIFORM_BUFFER, s.point, b->id, static_cast<GLintptr>(off),
                                 static_cast<GLsizeiptr>(range));
            break;
        }
    }
    // Texture + sampler
    for (u32 i = 0; i < prog.texCount; ++i) {
        const TexUnit& t = prog.texs[i];
        const GroupRes* g = m_dev.m_groups.get(m_groups[t.set]);
        if (!g) {
            TE_LOG_WARN("gles", "Shader can texture set %u binding %u nhung bind group chua set", t.set, t.binding);
            continue;
        }
        const TextureRes* tex = nullptr;
        SamplerHandle samplerHandle;
        for (const GroupEntry& e : g->entries) {
            if (e.entry.binding == t.binding) {
                tex = m_dev.m_textures.get(e.entry.texture);
                samplerHandle = e.entry.sampler;
                break;
            }
        }
        if (t.samplerSet != 0xFF) {
            if (const GroupRes* sg = m_dev.m_groups.get(m_groups[t.samplerSet])) {
                for (const GroupEntry& e : sg->entries) {
                    if (e.entry.binding == t.samplerBinding) {
                        samplerHandle = e.entry.sampler;
                        break;
                    }
                }
            }
        }
        gl.glActiveTexture(GL_TEXTURE0 + t.unit);
        gl.glBindTexture(tex ? tex->target : GL_TEXTURE_2D, tex ? tex->id : 0);
        const SamplerRes* smp = m_dev.m_samplers.get(samplerHandle);
        gl.glBindSampler(t.unit, smp ? smp->id : 0);
    }
    m_bindingsDirty = false;
}

bool Gles3CommandList::prepareDraw() {
    TE_ASSERT(m_inPass, "draw ngoai render pass");
    TE_ASSERT(m_pipeline.isValid(), "draw khi chua setPipeline");
    if (!m_inPass || !m_dev.m_pipelines.get(m_pipeline)) {
        return false;
    }
    if (m_pipelineDirty) {
        applyPipelineState();
    }
    if (m_bindingsDirty) {
        applyBindings();
    }
    return true;
}

// ---------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------
void Gles3CommandList::draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) {
    TE_ASSERT(firstInstance == 0, "GLES3: khong co base instance");
    if (!prepareDraw()) {
        return;
    }
    if (m_vertexDirty || m_vertexOffsetApplied != 0) {
        applyVertexState(0);
    }
    const PipelineRes* p = m_dev.m_pipelines.get(m_pipeline);
    if (instanceCount == 1) {
        m_dev.gl.glDrawArrays(p->topology, static_cast<GLint>(firstVertex), static_cast<GLsizei>(vertexCount));
    } else {
        m_dev.gl.glDrawArraysInstanced(p->topology, static_cast<GLint>(firstVertex), static_cast<GLsizei>(vertexCount),
                                       static_cast<GLsizei>(instanceCount));
    }
    ++m_dev.m_stats.drawCalls;
}

void Gles3CommandList::drawIndexed(u32 indexCount, u32 instanceCount, u32 firstIndex, i32 vertexOffset,
                                   u32 firstInstance) {
    TE_ASSERT(firstInstance == 0, "GLES3: khong co base instance");
    TE_ASSERT(m_indexBuffer.isValid(), "drawIndexed khi chua setIndexBuffer");
    if (!prepareDraw()) {
        return;
    }
    if (m_vertexDirty || m_vertexOffsetApplied != vertexOffset) {
        applyVertexState(vertexOffset);
    }
    const PipelineRes* p = m_dev.m_pipelines.get(m_pipeline);
    const void* off = offsetPtr(m_indexOffset + static_cast<u64>(firstIndex) * m_indexSize);
    if (instanceCount == 1) {
        m_dev.gl.glDrawElements(p->topology, static_cast<GLsizei>(indexCount), m_indexType, off);
    } else {
        m_dev.gl.glDrawElementsInstanced(p->topology, static_cast<GLsizei>(indexCount), m_indexType, off,
                                         static_cast<GLsizei>(instanceCount));
    }
    ++m_dev.m_stats.drawCalls;
}

void Gles3CommandList::drawIndexedIndirect(BufferHandle args, u64 offset, u32 drawCount, u32 stride) {
    // Fallback: doc args ve CPU (cham, chi de API day du; caps.indirectDraw = false nen renderer khong dung).
    const BufferRes* b = m_dev.m_buffers.get(args);
    if (!b || drawCount == 0) {
        return;
    }
    Funcs& gl = m_dev.gl;
    gl.glBindBuffer(GL_COPY_READ_BUFFER, b->id);
    const u64 bytes = static_cast<u64>(drawCount - 1) * stride + sizeof(DrawIndexedIndirectArgs);
    const u8* p = static_cast<const u8*>(
        gl.glMapBufferRange(GL_COPY_READ_BUFFER, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(bytes), GL_MAP_READ_BIT));
    if (!p) {
        return;
    }
    Vector<DrawIndexedIndirectArgs> cmds(systemAllocator(), MemTag::Rhi);
    cmds.resize(drawCount);
    for (u32 i = 0; i < drawCount; ++i) {
        std::memcpy(&cmds[i], p + static_cast<u64>(i) * stride, sizeof(DrawIndexedIndirectArgs));
    }
    gl.glUnmapBuffer(GL_COPY_READ_BUFFER);
    for (u32 i = 0; i < drawCount; ++i) {
        const DrawIndexedIndirectArgs& c = cmds[i];
        if (c.firstInstance != 0) {
            TE_LOG_WARN("gles", "drawIndexedIndirect: firstInstance != 0 khong ho tro, bo qua lenh %u", i);
            continue;
        }
        drawIndexed(c.indexCount, c.instanceCount, c.firstIndex, c.vertexOffset, 0);
    }
}

void Gles3CommandList::dispatch(u32, u32, u32) { TE_ASSERT(false, "GLES 3.0 khong co compute"); }

// ---------------------------------------------------------------------------
// Copy
// ---------------------------------------------------------------------------
void Gles3CommandList::copyBuffer(BufferHandle src, u64 srcOffset, BufferHandle dst, u64 dstOffset, u64 size) {
    TE_ASSERT(!m_inPass, "copyBuffer trong render pass");
    const BufferRes* s = m_dev.m_buffers.get(src);
    const BufferRes* d = m_dev.m_buffers.get(dst);
    if (!s || !d) {
        return;
    }
    Funcs& gl = m_dev.gl;
    gl.glBindBuffer(GL_COPY_READ_BUFFER, s->id);
    gl.glBindBuffer(GL_COPY_WRITE_BUFFER, d->id);
    gl.glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, static_cast<GLintptr>(srcOffset),
                           static_cast<GLintptr>(dstOffset), static_cast<GLsizeiptr>(size));
}

void Gles3CommandList::copyBufferToTexture(BufferHandle src, u64 srcOffset, TextureHandle dst, u32 mip, u32 layer) {
    TE_ASSERT(!m_inPass, "copyBufferToTexture trong render pass");
    const BufferRes* s = m_dev.m_buffers.get(src);
    const TextureRes* t = m_dev.m_textures.get(dst);
    if (!s || !t || t->renderbuffer || t->swapchain) {
        return;
    }
    Funcs& gl = m_dev.gl;
    const GlFormat f = toGlFormat(t->desc.format);
    const u32 w = t->desc.width >> mip ? t->desc.width >> mip : 1;
    const u32 h = t->desc.height >> mip ? t->desc.height >> mip : 1;
    const u32 bw = (w + f.blockW - 1) / f.blockW, bh = (h + f.blockH - 1) / f.blockH;
    const GLsizei imageSize = static_cast<GLsizei>(static_cast<u64>(bw) * bh * f.blockBytes);
    gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, s->id); // PBO: offset lam con tro
    gl.glActiveTexture(GL_TEXTURE0 + kMaxTexUnits - 1);
    gl.glBindTexture(t->target, t->id);
    const void* off = offsetPtr(srcOffset);
    if (t->target == GL_TEXTURE_2D || t->target == GL_TEXTURE_CUBE_MAP) {
        const GLenum face = t->target == GL_TEXTURE_CUBE_MAP ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + layer : GL_TEXTURE_2D;
        if (f.compressed) {
            gl.glCompressedTexSubImage2D(face, static_cast<GLint>(mip), 0, 0, static_cast<GLsizei>(w),
                                         static_cast<GLsizei>(h), f.internalFormat, imageSize, off);
        } else {
            gl.glTexSubImage2D(face, static_cast<GLint>(mip), 0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h),
                               f.format, f.type, off);
        }
    } else {
        if (f.compressed) {
            gl.glCompressedTexSubImage3D(t->target, static_cast<GLint>(mip), 0, 0, static_cast<GLint>(layer),
                                         static_cast<GLsizei>(w), static_cast<GLsizei>(h), 1, f.internalFormat,
                                         imageSize, off);
        } else {
            gl.glTexSubImage3D(t->target, static_cast<GLint>(mip), 0, 0, static_cast<GLint>(layer),
                               static_cast<GLsizei>(w), static_cast<GLsizei>(h), 1, f.format, f.type, off);
        }
    }
    gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    m_bindingsDirty = true; // da dong vao texture unit cuoi
}

void Gles3CommandList::pushDebugGroup(const char* name) {
    if (m_dev.hasDebug()) {
        m_dev.gl.pushDebugGroup(kDebugSourceApplication, 0, -1, name);
    }
}

void Gles3CommandList::popDebugGroup() {
    if (m_dev.hasDebug()) {
        m_dev.gl.popDebugGroup();
    }
}

} // namespace te::rhi::gl
