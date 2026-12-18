// Backend renderer Dear ImGui tren RHI (te::editor). Mo hinh giong te::ui: pipeline alpha blend khong depth, vertex
// ImDrawVert (pos, uv, RGBA8) khop shaders/editor.vert, buffer dong CpuToGpu theo slot frame, texture tu ImTextureData.
#include <te/editor/imgui_rhi.h>

#include <te/core/log.h>
#include <te/core/time.h>

#include "compiled/editor_frag.glsl.h"
#include "compiled/editor_frag.msl.h"
#include "compiled/editor_frag.spv.h"
#include "compiled/editor_vert.glsl.h"
#include "compiled/editor_vert.msl.h"
#include "compiled/editor_vert.spv.h"

#include <imgui.h>

#include <cstring>

namespace te::editor {

using namespace te::rhi;

namespace {

static_assert(sizeof(ImDrawVert) == 20, "ImDrawVert phai la pos2 + uv2 + col u32 (khop editor.vert)");
static_assert(sizeof(ImDrawIdx) == 2, "ImDrawIdx 16-bit (IndexFormat::U16 + VtxOffset)");

struct EditorUbo {
    float4x4 transform;
};

Span<const u8> pickBlob(Backend b, Span<const u8> spv, Span<const u8> msl, Span<const u8> glsl) {
    switch (b) {
    case Backend::Metal: return msl;
    case Backend::Gles3: return glsl;
    default: return spv;
    }
}

constexpr u32 kInvalidTex = ~0u;

} // namespace

bool ImGuiRhiRenderer::init(Device* dev, u32 framesInFlight) {
    if (!dev) return false;
    m_dev = dev;
    const DeviceCaps& caps = dev->caps();
    ShaderDesc vsd;
    vsd.stage = ShaderStage::Vertex;
    vsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_editor_vert_spv, k_editor_vert_spv_size),
                            Span<const u8>(k_editor_vert_msl, k_editor_vert_msl_size), Span<const u8>(k_editor_vert_glsl, k_editor_vert_glsl_size));
    vsd.debugName = "editor.vert";
    ShaderDesc fsd;
    fsd.stage = ShaderStage::Fragment;
    fsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_editor_frag_spv, k_editor_frag_spv_size),
                            Span<const u8>(k_editor_frag_msl, k_editor_frag_msl_size), Span<const u8>(k_editor_frag_glsl, k_editor_frag_glsl_size));
    fsd.debugName = "editor.frag";
    m_vs = dev->createShader(vsd);
    m_fs = dev->createShader(fsd);
    const u8 vsOnly = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Vertex));
    const u8 fsOnly = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment));
    const BindGroupLayoutEntry le0{0, BindingType::UniformBuffer, 1, vsOnly};
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(&le0, 1);
    ld.debugName = "editor_ubo_layout";
    m_layoutUbo = dev->createBindGroupLayout(ld);
    const BindGroupLayoutEntry le1[2] = {{0, BindingType::SampledTexture, 1, fsOnly}, {1, BindingType::Sampler, 1, fsOnly}};
    ld.entries = Span<const BindGroupLayoutEntry>(le1, 2);
    ld.debugName = "editor_tex_layout";
    m_layoutTex = dev->createBindGroupLayout(ld);
    SamplerDesc sd;
    sd.minFilter = sd.magFilter = Filter::Linear;
    sd.mipFilter = Filter::Nearest;
    sd.addressU = sd.addressV = sd.addressW = AddressMode::ClampToEdge;
    m_sampler = dev->createSampler(sd);
    if (!m_vs.isValid() || !m_fs.isValid() || !m_layoutUbo.isValid() || !m_layoutTex.isValid() || !m_sampler.isValid()) {
        TE_LOG_ERROR("editor", "imgui: khong tao duoc shader/layout");
        shutdown();
        return false;
    }
    m_uboStride = alignUp(static_cast<u64>(sizeof(EditorUbo)), static_cast<u64>(caps.uniformBufferAlignment));
    m_slots.resize(framesInFlight ? framesInFlight : 1u);
    for (Slot& s : m_slots) {
        BufferDesc bd;
        bd.size = m_uboStride;
        bd.usage = BufferUsage::Uniform;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "editor_ubo";
        s.ubo = dev->createBuffer(bd);
        BindGroupEntry e;
        e.binding = 0;
        e.buffer = s.ubo;
        e.bufferRange = sizeof(EditorUbo);
        BindGroupDesc gd;
        gd.layout = m_layoutUbo;
        gd.entries = Span<const BindGroupEntry>(&e, 1);
        gd.debugName = "editor_ubo_group";
        s.group = dev->createBindGroup(gd);
        if (!s.ubo.isValid() || !s.group.isValid() || !ensureBuffers(s, 64 * 1024, 32 * 1024)) {
            TE_LOG_ERROR("editor", "imgui: khong tao duoc buffer");
            shutdown();
            return false;
        }
    }
    const VertexBinding binding{static_cast<u32>(sizeof(ImDrawVert)), false};
    const VertexAttribute attrs[] = {{0, 0, Format::RG32_FLOAT, 0}, {1, 0, Format::RG32_FLOAT, 8}, {2, 0, Format::RGBA8_UNORM, 16}};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    ct.blendEnable = true;
    ct.srcColor = BlendFactor::SrcAlpha;
    ct.dstColor = BlendFactor::OneMinusSrcAlpha;
    ct.srcAlpha = BlendFactor::One;
    ct.dstAlpha = BlendFactor::OneMinusSrcAlpha;
    const BindGroupLayoutHandle layouts[2] = {m_layoutUbo, m_layoutTex};
    RenderPipelineDesc pd;
    pd.vertex = m_vs;
    pd.fragment = m_fs;
    pd.vertexBindings = Span<const VertexBinding>(&binding, 1);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, 3);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 2);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::Undefined;
    pd.depthStencil.depthTest = false;
    pd.depthStencil.depthWrite = false;
    pd.cullMode = CullMode::None;
    pd.debugName = "editor_imgui";
    m_pso = dev->createRenderPipeline(pd);
    m_psoFormat = caps.swapchainFormat;
    if (!m_pso.isValid()) {
        TE_LOG_ERROR("editor", "imgui: khong tao duoc pipeline");
        shutdown();
        return false;
    }
    ImGuiIO& io = ImGui::GetIO();
    io.BackendRendererName = "te_rhi";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
    TE_LOG_INFO("editor", "imgui %s: backend RHI %s, %u slot", IMGUI_VERSION, backendName(caps.backend), static_cast<u32>(m_slots.size()));
    return true;
}

void ImGuiRhiRenderer::shutdown() {
    if (!m_dev) return;
    m_dev->waitIdle();
    // ImGui co the da huy context: chi dua texture ve trang thai Destroyed neu context con
    if (ImGui::GetCurrentContext()) {
        for (ImTextureData* td : ImGui::GetPlatformIO().Textures) {
            if (td->GetTexID() != ImTextureID_Invalid) {
                td->SetTexID(ImTextureID_Invalid);
                td->SetStatus(ImTextureStatus_Destroyed);
            }
        }
        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = nullptr;
        io.BackendFlags &= ~(ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures);
    }
    for (Upload& up : m_uploads) m_dev->destroyBuffer(up.staging);
    m_uploads.clear();
    for (u32 i = 0; i < static_cast<u32>(m_textures.size()); ++i) {
        if (m_textures[i].alive) destroyTexture(i);
    }
    m_textures.clear();
    for (Slot& s : m_slots) {
        if (s.vb.isValid()) m_dev->destroyBuffer(s.vb);
        if (s.ib.isValid()) m_dev->destroyBuffer(s.ib);
        if (s.group.isValid()) m_dev->destroyBindGroup(s.group);
        if (s.ubo.isValid()) m_dev->destroyBuffer(s.ubo);
    }
    m_slots.clear();
    if (m_pso.isValid()) m_dev->destroyPipeline(m_pso);
    if (m_sampler.isValid()) m_dev->destroySampler(m_sampler);
    if (m_layoutTex.isValid()) m_dev->destroyBindGroupLayout(m_layoutTex);
    if (m_layoutUbo.isValid()) m_dev->destroyBindGroupLayout(m_layoutUbo);
    if (m_fs.isValid()) m_dev->destroyShader(m_fs);
    if (m_vs.isValid()) m_dev->destroyShader(m_vs);
    m_pso = {};
    m_sampler = {};
    m_layoutTex = m_layoutUbo = {};
    m_fs = m_vs = {};
    m_dev = nullptr;
}

bool ImGuiRhiRenderer::ensureBuffers(Slot& s, u64 vbBytes, u64 ibBytes) {
    if (vbBytes > s.vbCap) {
        if (s.vb.isValid()) m_dev->destroyBuffer(s.vb);
        u64 cap = s.vbCap ? s.vbCap : 64 * 1024;
        while (cap < vbBytes) cap *= 2;
        BufferDesc bd;
        bd.size = cap;
        bd.usage = BufferUsage::Vertex;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "editor_vb";
        s.vb = m_dev->createBuffer(bd);
        s.vbCap = s.vb.isValid() ? cap : 0;
    }
    if (ibBytes > s.ibCap) {
        if (s.ib.isValid()) m_dev->destroyBuffer(s.ib);
        u64 cap = s.ibCap ? s.ibCap : 32 * 1024;
        while (cap < ibBytes) cap *= 2;
        BufferDesc bd;
        bd.size = cap;
        bd.usage = BufferUsage::Index;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "editor_ib";
        s.ib = m_dev->createBuffer(bd);
        s.ibCap = s.ib.isValid() ? cap : 0;
    }
    return s.vb.isValid() && s.ib.isValid();
}

u32 ImGuiRhiRenderer::createTexture(u32 w, u32 h) {
    TextureDesc td;
    td.width = w;
    td.height = h;
    td.format = Format::RGBA8_UNORM;
    td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
    td.debugName = "editor_tex";
    Tex t;
    t.tex = m_dev->createTexture(td);
    if (!t.tex.isValid()) return kInvalidTex;
    BindGroupEntry e[2];
    e[0].binding = 0;
    e[0].texture = t.tex;
    e[1].binding = 1;
    e[1].sampler = m_sampler;
    BindGroupDesc gd;
    gd.layout = m_layoutTex;
    gd.entries = Span<const BindGroupEntry>(e, 2);
    gd.debugName = "editor_tex_group";
    t.group = m_dev->createBindGroup(gd);
    if (!t.group.isValid()) {
        m_dev->destroyTexture(t.tex);
        return kInvalidTex;
    }
    t.width = w;
    t.height = h;
    t.alive = true;
    for (u32 i = 0; i < static_cast<u32>(m_textures.size()); ++i) {
        if (!m_textures[i].alive) {
            m_textures[i] = t;
            return i;
        }
    }
    m_textures.pushBack(t);
    return static_cast<u32>(m_textures.size() - 1);
}

void ImGuiRhiRenderer::destroyTexture(u32 index) {
    if (index >= m_textures.size() || !m_textures[index].alive) return;
    Tex& t = m_textures[index];
    for (usize i = 0; i < m_uploads.size();) { // staging chua ghi lenh cho texture nay -> bo
        if (m_uploads[i].tex == t.tex) {
            m_dev->destroyBuffer(m_uploads[i].staging);
            m_uploads.eraseSwap(i);
        } else {
            ++i;
        }
    }
    m_dev->destroyBindGroup(t.group);
    m_dev->destroyTexture(t.tex);
    t = Tex{};
}

void ImGuiRhiRenderer::queueUpload(u32 index, ImTextureData* td) {
    // Upload ca texture (don gian; atlas font nho, cap nhat hiem). Alpha8 -> RGBA8 (mau trang, alpha = gia tri).
    const Tex& t = m_textures[index];
    const usize bytes = static_cast<usize>(t.width) * t.height * 4u;
    BufferDesc bd;
    bd.size = bytes;
    bd.usage = BufferUsage::TransferSrc;
    bd.memory = MemoryUsage::CpuToGpu;
    bd.debugName = "editor_tex_staging";
    Upload up;
    if (td->Format == ImTextureFormat_RGBA32) {
        up.staging = m_dev->createBuffer(bd, Span<const u8>(static_cast<const u8*>(td->GetPixels()), bytes));
    } else {
        Vector<u8> rgba{systemAllocator(), MemTag::Renderer};
        rgba.resize(bytes);
        const u8* a = static_cast<const u8*>(td->GetPixels());
        for (usize i = 0; i < static_cast<usize>(t.width) * t.height; ++i) {
            rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = a[i];
        }
        up.staging = m_dev->createBuffer(bd, rgba.span());
    }
    if (!up.staging.isValid()) return;
    up.tex = t.tex;
    m_uploads.pushBack(up);
    ++m_stats.textureUploads;
}

void ImGuiRhiRenderer::updateTextures(ImDrawData* dd) {
    ImVector<ImTextureData*>* list = dd && dd->Textures ? dd->Textures : &ImGui::GetPlatformIO().Textures;
    for (ImTextureData* td : *list) {
        if (td->Status == ImTextureStatus_OK) continue;
        if (td->Status == ImTextureStatus_WantCreate) {
            const u32 idx = createTexture(static_cast<u32>(td->Width), static_cast<u32>(td->Height));
            if (idx == kInvalidTex) {
                TE_LOG_WARN("editor", "imgui: khong tao duoc texture %dx%d", td->Width, td->Height);
                continue;
            }
            queueUpload(idx, td);
            td->SetTexID(static_cast<ImTextureID>(idx + 1));
            td->SetStatus(ImTextureStatus_OK);
        } else if (td->Status == ImTextureStatus_WantUpdates) {
            const u32 idx = static_cast<u32>(td->GetTexID()) - 1;
            if (idx < m_textures.size() && m_textures[idx].alive) queueUpload(idx, td);
            td->SetStatus(ImTextureStatus_OK);
        } else if (td->Status == ImTextureStatus_WantDestroy && td->UnusedFrames > static_cast<int>(m_slots.size())) {
            const u32 idx = static_cast<u32>(td->GetTexID()) - 1;
            destroyTexture(idx);
            td->SetTexID(ImTextureID_Invalid);
            td->SetStatus(ImTextureStatus_Destroyed);
        }
    }
    u32 alive = 0;
    for (const Tex& t : m_textures) alive += t.alive ? 1u : 0u;
    m_stats.textures = alive;
}

void ImGuiRhiRenderer::render(const renderer::SceneRenderTarget& rt, ImDrawData* dd) {
    if (!m_dev) return;
    Stopwatch sw;
    m_stats.draws = m_stats.vertices = m_stats.indices = 0;
    updateTextures(dd);
    const bool haveDraw = dd && dd->Valid && dd->TotalVtxCount > 0 && dd->TotalIdxCount > 0 && dd->CmdLists.Size > 0;
    if (m_uploads.empty() && !haveDraw) return;
    if (m_dev->caps().swapchainFormat != m_psoFormat) {
        TE_LOG_WARN("editor", "imgui: format swapchain doi -> bo ve frame nay");
        return;
    }
    Slot& s = m_slots[m_slot];
    m_slot = (m_slot + 1) % static_cast<u32>(m_slots.size());
    if (haveDraw) {
        const u64 vbBytes = static_cast<u64>(dd->TotalVtxCount) * sizeof(ImDrawVert);
        const u64 ibBytes = static_cast<u64>(dd->TotalIdxCount) * sizeof(ImDrawIdx);
        if (!ensureBuffers(s, vbBytes, ibBytes)) return;
        auto* vp = static_cast<u8*>(m_dev->mapBuffer(s.vb));
        auto* ip = static_cast<u8*>(m_dev->mapBuffer(s.ib));
        u64 vo = 0, io = 0;
        for (const ImDrawList* cl : dd->CmdLists) {
            std::memcpy(vp + vo, cl->VtxBuffer.Data, static_cast<usize>(cl->VtxBuffer.Size) * sizeof(ImDrawVert));
            std::memcpy(ip + io, cl->IdxBuffer.Data, static_cast<usize>(cl->IdxBuffer.Size) * sizeof(ImDrawIdx));
            vo += static_cast<u64>(cl->VtxBuffer.Size) * sizeof(ImDrawVert);
            io += static_cast<u64>(cl->IdxBuffer.Size) * sizeof(ImDrawIdx);
        }
        m_dev->unmapBuffer(s.vb);
        m_dev->unmapBuffer(s.ib);
        m_stats.vertexBytes = s.vbCap;
        m_stats.indexBytes = s.ibCap;
        EditorUbo u;
        const f32 L = dd->DisplayPos.x, R = dd->DisplayPos.x + dd->DisplaySize.x;
        const f32 T = dd->DisplayPos.y, B = dd->DisplayPos.y + dd->DisplaySize.y;
        u.transform = rt.preRotation * float4x4::orthographic(L, R, B, T, -1.0f, 1.0f);
        void* up = m_dev->mapBuffer(s.ubo);
        std::memcpy(up, &u, sizeof(u));
        m_dev->unmapBuffer(s.ubo);
    }
    CommandList* cmd = m_dev->beginCommandList();
    cmd->pushDebugGroup("editor_imgui");
    for (Upload& up : m_uploads) {
        cmd->copyBufferToTexture(up.staging, 0, up.tex, 0, 0);
        m_dev->destroyBuffer(up.staging);
    }
    m_uploads.clear();
    if (haveDraw) {
        ColorAttachment ca;
        ca.texture = rt.color;
        ca.load = LoadOp::Load;
        ca.store = StoreOp::Store;
        RenderPassDesc rp;
        rp.colors = Span<const ColorAttachment>(&ca, 1);
        rp.width = rt.width;
        rp.height = rt.height;
        rp.debugName = "editor_imgui";
        cmd->beginRenderPass(rp);
        cmd->setPipeline(m_pso);
        cmd->setBindGroup(0, s.group);
        cmd->setVertexBuffer(0, s.vb);
        cmd->setIndexBuffer(s.ib, IndexFormat::U16);
        const f32 sx = dd->FramebufferScale.x, sy = dd->FramebufferScale.y;
        const f32 fbW = static_cast<f32>(rt.width), fbH = static_cast<f32>(rt.height);
        u32 vtxBase = 0, idxBase = 0;
        u32 lastTex = kInvalidTex;
        for (const ImDrawList* cl : dd->CmdLists) {
            for (const ImDrawCmd& c : cl->CmdBuffer) {
                if (c.UserCallback) {
                    if (c.UserCallback != ImGui::GetPlatformIO().DrawCallback_ResetRenderState) c.UserCallback(cl, &c);
                    continue;
                }
                const f32 cx0 = max(0.0f, (c.ClipRect.x - dd->DisplayPos.x) * sx), cy0 = max(0.0f, (c.ClipRect.y - dd->DisplayPos.y) * sy);
                const f32 cx1 = min(fbW, (c.ClipRect.z - dd->DisplayPos.x) * sx), cy1 = min(fbH, (c.ClipRect.w - dd->DisplayPos.y) * sy);
                if (cx1 <= cx0 || cy1 <= cy0 || c.ElemCount == 0) continue;
                const u32 tex = static_cast<u32>(c.GetTexID()) - 1;
                if (tex >= m_textures.size() || !m_textures[tex].alive) continue;
                if (tex != lastTex) {
                    cmd->setBindGroup(1, m_textures[tex].group);
                    lastTex = tex;
                }
                cmd->setScissor(static_cast<i32>(cx0), static_cast<i32>(cy0), static_cast<u32>(cx1 - cx0), static_cast<u32>(cy1 - cy0));
                cmd->drawIndexed(c.ElemCount, 1, idxBase + c.IdxOffset, static_cast<i32>(vtxBase + c.VtxOffset), 0);
                ++m_stats.draws;
                m_stats.indices += c.ElemCount;
            }
            vtxBase += static_cast<u32>(cl->VtxBuffer.Size);
            idxBase += static_cast<u32>(cl->IdxBuffer.Size);
        }
        m_stats.vertices = static_cast<u32>(dd->TotalVtxCount);
        cmd->setScissor(0, 0, rt.width, rt.height);
        cmd->endRenderPass();
    }
    cmd->popDebugGroup();
    CommandList* lists[] = {cmd};
    m_dev->submit(Span<CommandList* const>(lists, 1));
    m_stats.cpuMs = static_cast<f32>(sw.elapsedMs());
}

} // namespace te::editor
