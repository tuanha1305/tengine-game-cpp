#include <te/renderer/upscale.h>

#include "compiled/blit_frag.glsl.h"
#include "compiled/blit_frag.msl.h"
#include "compiled/blit_frag.spv.h"
#include "compiled/blit_vert.glsl.h"
#include "compiled/blit_vert.msl.h"
#include "compiled/blit_vert.spv.h"
#include "compiled/bloom_composite_frag.glsl.h"
#include "compiled/bloom_composite_frag.msl.h"
#include "compiled/bloom_composite_frag.spv.h"
#include "compiled/bloom_down_frag.glsl.h"
#include "compiled/bloom_down_frag.msl.h"
#include "compiled/bloom_down_frag.spv.h"

#include <te/core/cvar.h>
#include <te/core/log.h>

#include <cmath>
#include <cstring>

namespace te::renderer {

using namespace rhi;

namespace {
CVarFloat g_cvRenderScale("r.renderScale", 1.0f, "Ty le do phan giai scene so voi man hinh (0.5..1; UI ve o do phan giai that)", CVar_Tier);
// Ngan sach pixel scene theo tier: man hinh 2400x1080 (Redmi Note 11) o scale 0.7 van la 1.27 Mpix, qua suc Adreno 610;
// gioi han theo so pixel -> scale hieu dung = min(r.renderScale, sqrt(maxPixels / (W*H))), khong duoi 0.5.
CVarInt g_cvRenderMaxPixels("r.renderMaxPixels", 0, "So pixel toi da cua scene (0 = khong gioi han; Low 921600 = 1280x720)", CVar_Tier);
CVarBool g_cvBloom("r.bloom", true, "Bloom + vignette (post 2 pass: bright 1/4 canh + ghep; lacduong post.js); tier Low tat", CVar_Tier);

Span<const u8> pickBlob(Backend b, Span<const u8> spv, Span<const u8> msl, Span<const u8> glsl) {
    return b == Backend::Metal ? msl : b == Backend::Gles3 ? glsl : spv;
}
struct QuadVertex {
    f32 x, y, u, v;
};
struct PostUbo {
    float4 px;     // xy = 1 / kich thuoc src
    float4 params; // x = bloom power, y = vignette, z = LUT blend, w = grade
};
} // namespace

bool ScreenBlit::bloomEnabled() noexcept { return g_cvBloom.get(); }

f32 ScreenBlit::renderScale() noexcept {
    const f32 s = g_cvRenderScale.get();
    return s < 0.5f ? 0.5f : s > 1.0f ? 1.0f : s;
}

f32 ScreenBlit::renderScale(u32 width, u32 height) noexcept {
    f32 s = renderScale();
    const i32 maxPx = g_cvRenderMaxPixels.get();
    const f64 px = static_cast<f64>(width) * static_cast<f64>(height);
    if (maxPx > 0 && px > static_cast<f64>(maxPx)) {
        const f32 cap = static_cast<f32>(std::sqrt(static_cast<f64>(maxPx) / px));
        if (cap < s) s = cap;
    }
    if (s < 0.5f) s = 0.5f;
    // Governor (quality.h): r.dynamicScale 0.5..1 nhan them; san chung 0.35 (1200x540 -> 600x270 la cuoi cung)
    static const CVar* dyn = CVarRegistry::find("r.dynamicScale");
    if (dyn) {
        f32 d = dyn->asFloat();
        d = d < 0.5f ? 0.5f : d > 1.0f ? 1.0f : d;
        s *= d;
    }
    return s < 0.35f ? 0.35f : s;
}

u32 ScreenBlit::scaled(u32 v, f32 scale) noexcept {
    const u32 r = static_cast<u32>(std::lround(static_cast<f64>(v) * static_cast<f64>(scale)));
    return r < 1u ? 1u : r;
}

ScreenBlit::~ScreenBlit() {
    if (m_dev) {
        shutdown();
    }
}

bool ScreenBlit::init(Device* dev) {
    TE_ASSERT(!m_dev);
    m_dev = dev;
    const DeviceCaps& caps = dev->caps();
    ShaderDesc vsd;
    vsd.stage = ShaderStage::Vertex;
    vsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_blit_vert_spv, k_blit_vert_spv_size), Span<const u8>(k_blit_vert_msl, k_blit_vert_msl_size),
                            Span<const u8>(k_blit_vert_glsl, k_blit_vert_glsl_size));
    vsd.debugName = "blit.vert";
    ShaderDesc fsd;
    fsd.stage = ShaderStage::Fragment;
    fsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_blit_frag_spv, k_blit_frag_spv_size), Span<const u8>(k_blit_frag_msl, k_blit_frag_msl_size),
                            Span<const u8>(k_blit_frag_glsl, k_blit_frag_glsl_size));
    fsd.debugName = "blit.frag";
    m_vs = dev->createShader(vsd);
    m_fs = dev->createShader(fsd);
    const u8 fsOnly = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment));
    const BindGroupLayoutEntry le[2] = {{0, BindingType::SampledTexture, 1, fsOnly}, {1, BindingType::Sampler, 1, fsOnly}};
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(le, 2);
    ld.debugName = "blit_layout";
    m_layout = dev->createBindGroupLayout(ld);
    SamplerDesc sd;
    sd.minFilter = sd.magFilter = Filter::Linear;
    sd.mipFilter = Filter::Nearest;
    sd.addressU = sd.addressV = sd.addressW = AddressMode::ClampToEdge;
    m_sampler = dev->createSampler(sd);
    BufferDesc bd;
    bd.size = sizeof(QuadVertex) * 6;
    bd.usage = BufferUsage::Vertex;
    bd.memory = MemoryUsage::CpuToGpu;
    bd.debugName = "blit_vb";
    m_vb = dev->createBuffer(bd);
    const VertexBinding binding{static_cast<u32>(sizeof(QuadVertex)), false};
    const VertexAttribute attrs[] = {{0, 0, Format::RG32_FLOAT, 0}, {1, 0, Format::RG32_FLOAT, 8}};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    RenderPipelineDesc pd;
    pd.vertex = m_vs;
    pd.fragment = m_fs;
    pd.vertexBindings = Span<const VertexBinding>(&binding, 1);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, 2);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(&m_layout, 1);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::Undefined;
    pd.depthStencil.depthTest = false;
    pd.depthStencil.depthWrite = false;
    pd.cullMode = CullMode::None;
    pd.debugName = "screen_blit";
    m_pso = dev->createRenderPipeline(pd);
    if (!m_vs.isValid() || !m_fs.isValid() || !m_layout.isValid() || !m_sampler.isValid() || !m_vb.isValid() || !m_pso.isValid()) {
        TE_LOG_ERROR("renderer", "ScreenBlit: khong tao duoc tai nguyen");
        shutdown();
        return false;
    }
    // quad identity cho pass offscreen (bloom down): uv hang 0 = tren
    bd.debugName = "blit_vb_ident";
    m_vbIdent = dev->createBuffer(bd);
    if (m_vbIdent.isValid()) {
        const QuadVertex c[4] = {{-1, -1, 0, 1}, {1, -1, 1, 1}, {1, 1, 1, 0}, {-1, 1, 0, 0}};
        const QuadVertex v[6] = {c[0], c[1], c[2], c[0], c[2], c[3]};
        void* p = dev->mapBuffer(m_vbIdent);
        std::memcpy(p, v, sizeof(v));
        dev->unmapBuffer(m_vbIdent);
    }
    if (!initPost(caps)) TE_LOG_WARN("renderer", "ScreenBlit: khong tao duoc pipeline post (bloom) -> chi blit");
    return true;
}

bool ScreenBlit::initPost(const DeviceCaps& caps) {
    Device* dev = m_dev;
    ShaderDesc fsd;
    fsd.stage = ShaderStage::Fragment;
    fsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_bloom_down_frag_spv, k_bloom_down_frag_spv_size),
                            Span<const u8>(k_bloom_down_frag_msl, k_bloom_down_frag_msl_size), Span<const u8>(k_bloom_down_frag_glsl, k_bloom_down_frag_glsl_size));
    fsd.debugName = "bloom_down.frag";
    m_fsDown = dev->createShader(fsd);
    fsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_bloom_composite_frag_spv, k_bloom_composite_frag_spv_size),
                            Span<const u8>(k_bloom_composite_frag_msl, k_bloom_composite_frag_msl_size),
                            Span<const u8>(k_bloom_composite_frag_glsl, k_bloom_composite_frag_glsl_size));
    fsd.debugName = "bloom_composite.frag";
    m_fsComposite = dev->createShader(fsd);
    const u8 fsOnly = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment));
    const BindGroupLayoutEntry le[6] = {{0, BindingType::SampledTexture, 1, fsOnly},
                                        {1, BindingType::Sampler, 1, fsOnly},
                                        {2, BindingType::SampledTexture, 1, fsOnly},
                                        {3, BindingType::UniformBuffer, 1, fsOnly},
                                        {4, BindingType::SampledTexture, 1, fsOnly},
                                        {5, BindingType::SampledTexture, 1, fsOnly}};
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(le, 6);
    ld.debugName = "post_layout";
    m_postLayout = dev->createBindGroupLayout(ld);
    const VertexBinding binding{static_cast<u32>(sizeof(QuadVertex)), false};
    const VertexAttribute attrs[] = {{0, 0, Format::RG32_FLOAT, 0}, {1, 0, Format::RG32_FLOAT, 8}};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat; // bloom RT cung format (UNORM 8 bit, gia tri linear < 0.3)
    RenderPipelineDesc pd;
    pd.vertex = m_vs;
    pd.vertexBindings = Span<const VertexBinding>(&binding, 1);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, 2);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(&m_postLayout, 1);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::Undefined;
    pd.depthStencil.depthTest = false;
    pd.depthStencil.depthWrite = false;
    pd.cullMode = CullMode::None;
    pd.fragment = m_fsDown;
    pd.debugName = "bloom_down";
    m_psoDown = dev->createRenderPipeline(pd);
    pd.fragment = m_fsComposite;
    pd.debugName = "bloom_composite";
    m_psoComposite = dev->createRenderPipeline(pd);
    BufferDesc bd;
    bd.size = sizeof(PostUbo);
    bd.usage = BufferUsage::Uniform;
    bd.memory = MemoryUsage::CpuToGpu;
    bd.debugName = "post_ubo";
    bool ok = m_fsDown.isValid() && m_fsComposite.isValid() && m_postLayout.isValid() && m_psoDown.isValid() && m_psoComposite.isValid() &&
              m_vbIdent.isValid();
    for (u32 i = 0; i < kPostRing; ++i) {
        m_postUbo[i] = dev->createBuffer(bd);
        ok = ok && m_postUbo[i].isValid();
    }
    if (!ok) {
        if (m_psoDown.isValid()) dev->destroyPipeline(m_psoDown);
        if (m_psoComposite.isValid()) dev->destroyPipeline(m_psoComposite);
        m_psoDown = m_psoComposite = PipelineHandle{};
    }
    return ok;
}

void ScreenBlit::ensureBloomTarget(u32 w, u32 h) {
    w = w < 1 ? 1 : w;
    h = h < 1 ? 1 : h;
    if (m_bloomTex.isValid() && m_bloomW == w && m_bloomH == h) return;
    m_dev->waitIdle(); // resize: texture cu co the dang duoc doc
    if (m_bloomTex.isValid()) m_dev->destroyTexture(m_bloomTex);
    for (u32 i = 0; i < kPostRing; ++i) {
        if (m_compositeGroup[i].isValid()) m_dev->destroyBindGroup(m_compositeGroup[i]);
        m_compositeGroup[i] = BindGroupHandle{};
    }
    TextureDesc td;
    td.format = m_dev->caps().swapchainFormat;
    td.width = w;
    td.height = h;
    td.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
    td.debugName = "bloom_quarter";
    m_bloomTex = m_dev->createTexture(td);
    m_bloomW = w;
    m_bloomH = h;
}

void ScreenBlit::ensurePostGroups(TextureHandle src, TextureHandle lutA, TextureHandle lutB) {
    if (!(m_postSrc == src && m_lutA == lutA && m_lutB == lutB)) {
        m_dev->waitIdle();
        for (u32 i = 0; i < kPostRing; ++i) {
            if (m_downGroup[i].isValid()) m_dev->destroyBindGroup(m_downGroup[i]);
            if (m_compositeGroup[i].isValid()) m_dev->destroyBindGroup(m_compositeGroup[i]);
            m_downGroup[i] = m_compositeGroup[i] = BindGroupHandle{};
        }
        m_postSrc = src;
        m_lutA = lutA;
        m_lutB = lutB;
    }
    for (u32 i = 0; i < kPostRing; ++i) {
        BindGroupEntry e[6];
        e[0].binding = 0;
        e[0].texture = src;
        e[1].binding = 1;
        e[1].sampler = m_sampler;
        e[2].binding = 2;
        e[3].binding = 3;
        e[3].buffer = m_postUbo[i];
        e[3].bufferRange = sizeof(PostUbo);
        e[4].binding = 4;
        e[4].texture = lutA.isValid() ? lutA : src;
        e[5].binding = 5;
        e[5].texture = lutB.isValid() ? lutB : src;
        BindGroupDesc gd;
        gd.layout = m_postLayout;
        gd.entries = Span<const BindGroupEntry>(e, 6);
        if (!m_downGroup[i].isValid()) {
            e[2].texture = src;
            gd.debugName = "post_down";
            m_downGroup[i] = m_dev->createBindGroup(gd);
        }
        if (!m_compositeGroup[i].isValid() && m_bloomTex.isValid()) {
            e[2].texture = m_bloomTex;
            gd.debugName = "post_composite";
            m_compositeGroup[i] = m_dev->createBindGroup(gd);
        }
    }
}

void ScreenBlit::shutdown() {
    if (!m_dev) {
        return;
    }
    Device* dev = m_dev;
    for (u32 i = 0; i < kPostRing; ++i) {
        if (m_downGroup[i].isValid()) dev->destroyBindGroup(m_downGroup[i]);
        if (m_compositeGroup[i].isValid()) dev->destroyBindGroup(m_compositeGroup[i]);
        if (m_postUbo[i].isValid()) dev->destroyBuffer(m_postUbo[i]);
        m_downGroup[i] = m_compositeGroup[i] = BindGroupHandle{};
        m_postUbo[i] = BufferHandle{};
    }
    if (m_bloomTex.isValid()) dev->destroyTexture(m_bloomTex);
    if (m_psoDown.isValid()) dev->destroyPipeline(m_psoDown);
    if (m_psoComposite.isValid()) dev->destroyPipeline(m_psoComposite);
    if (m_postLayout.isValid()) dev->destroyBindGroupLayout(m_postLayout);
    if (m_fsDown.isValid()) dev->destroyShader(m_fsDown);
    if (m_fsComposite.isValid()) dev->destroyShader(m_fsComposite);
    if (m_vbIdent.isValid()) dev->destroyBuffer(m_vbIdent);
    m_bloomTex = m_postSrc = m_lutA = m_lutB = TextureHandle{};
    m_bloomW = m_bloomH = 0;
    m_psoDown = m_psoComposite = PipelineHandle{};
    m_postLayout = BindGroupLayoutHandle{};
    m_fsDown = m_fsComposite = ShaderHandle{};
    m_vbIdent = BufferHandle{};
    if (m_group.isValid()) dev->destroyBindGroup(m_group);
    if (m_pso.isValid()) dev->destroyPipeline(m_pso);
    if (m_vb.isValid()) dev->destroyBuffer(m_vb);
    if (m_sampler.isValid()) dev->destroySampler(m_sampler);
    if (m_layout.isValid()) dev->destroyBindGroupLayout(m_layout);
    if (m_vs.isValid()) dev->destroyShader(m_vs);
    if (m_fs.isValid()) dev->destroyShader(m_fs);
    m_group = BindGroupHandle{};
    m_groupSrc = TextureHandle{};
    m_pso = PipelineHandle{};
    m_vb = BufferHandle{};
    m_sampler = SamplerHandle{};
    m_layout = BindGroupLayoutHandle{};
    m_vs = m_fs = ShaderHandle{};
    m_quadValid = false;
    m_dev = nullptr;
}

void ScreenBlit::ensureQuad(const float4x4& preRotation) {
    if (m_quadValid && std::memcmp(&m_quadRot, &preRotation, sizeof(float4x4)) == 0) {
        return;
    }
    if (m_quadValid) {
        m_dev->waitIdle(); // doi huong man hinh: hiem, buffer co the dang duoc GPU doc
    }
    m_quadRot = preRotation;
    m_quadValid = true;
    // Goc quad trong khong gian logic (NDC Y len) -> uv (hang 0 = tren); vi tri = preRotation * p (xoay ve huong swapchain).
    const f32 px[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
    const f32 py[4] = {-1.0f, -1.0f, 1.0f, 1.0f};
    QuadVertex corner[4];
    for (u32 i = 0; i < 4; ++i) {
        const float4 r = preRotation * float4(px[i], py[i], 0.0f, 1.0f);
        corner[i] = {r.x, r.y, 0.5f + 0.5f * px[i], 0.5f - 0.5f * py[i]};
    }
    const QuadVertex v[6] = {corner[0], corner[1], corner[2], corner[0], corner[2], corner[3]};
    void* p = m_dev->mapBuffer(m_vb);
    std::memcpy(p, v, sizeof(v));
    m_dev->unmapBuffer(m_vb);
}

void ScreenBlit::render(CommandList* cmd, TextureHandle src, TextureHandle dst, u32 dstWidth, u32 dstHeight, const float4x4& preRotation) {
    TE_ASSERT(m_dev && cmd);
    ensureQuad(preRotation);
    if (!m_group.isValid() || !(m_groupSrc == src)) {
        if (m_group.isValid()) {
            m_dev->waitIdle(); // src doi (resize): group cu co the con trong frame truoc
            m_dev->destroyBindGroup(m_group);
        }
        BindGroupEntry e[2];
        e[0].binding = 0;
        e[0].texture = src;
        e[1].binding = 1;
        e[1].sampler = m_sampler;
        BindGroupDesc gd;
        gd.layout = m_layout;
        gd.entries = Span<const BindGroupEntry>(e, 2);
        gd.debugName = "blit_src";
        m_group = m_dev->createBindGroup(gd);
        m_groupSrc = src;
    }
    ColorAttachment ca;
    ca.texture = dst;
    ca.load = LoadOp::DontCare; // quad phu kin
    ca.store = StoreOp::Store;
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.width = dstWidth;
    rp.height = dstHeight;
    rp.debugName = "screen_blit";
    cmd->pushDebugGroup("screen_blit");
    cmd->beginRenderPass(rp);
    cmd->setPipeline(m_pso);
    cmd->setBindGroup(0, m_group);
    cmd->setVertexBuffer(0, m_vb);
    cmd->draw(6, 1, 0, 0);
    cmd->endRenderPass();
    cmd->popDebugGroup();
}

void ScreenBlit::renderPost(CommandList* cmd, TextureHandle src, u32 srcWidth, u32 srcHeight, TextureHandle dst, u32 dstWidth,
                            u32 dstHeight, const float4x4& preRotation, const PostParams& params) {
    TE_ASSERT(m_dev && cmd);
    if (!postAvailable()) {
        render(cmd, src, dst, dstWidth, dstHeight, preRotation);
        return;
    }
    ensureQuad(preRotation);
    const bool bloom = params.bloomPower > 0.0f;
    if (bloom) ensureBloomTarget(srcWidth >> 2, srcHeight >> 2);
    ensurePostGroups(src, params.lutA, params.lutB);
    const u32 ring = m_postFrame++ % kPostRing;
    PostUbo u;
    u.px = float4(1.0f / static_cast<f32>(srcWidth ? srcWidth : 1u), 1.0f / static_cast<f32>(srcHeight ? srcHeight : 1u), 0.0f, 0.0f);
    const bool grade = params.lutA.isValid() && params.lutB.isValid();
    u.params = float4(bloom && m_compositeGroup[ring].isValid() ? params.bloomPower : 0.0f, params.vignette,
                      params.lutBlend, grade ? params.grade : 0.0f);
    void* p = m_dev->mapBuffer(m_postUbo[ring]);
    std::memcpy(p, &u, sizeof(u));
    m_dev->unmapBuffer(m_postUbo[ring]);
    cmd->pushDebugGroup("post");
    if (u.params.x > 0.0f) {
        ColorAttachment ca;
        ca.texture = m_bloomTex;
        ca.load = LoadOp::DontCare;
        ca.store = StoreOp::Store;
        RenderPassDesc rp;
        rp.colors = Span<const ColorAttachment>(&ca, 1);
        rp.width = m_bloomW;
        rp.height = m_bloomH;
        rp.debugName = "bloom_down";
        cmd->beginRenderPass(rp);
        cmd->setPipeline(m_psoDown);
        cmd->setBindGroup(0, m_downGroup[ring]);
        cmd->setVertexBuffer(0, m_vbIdent);
        cmd->draw(6, 1, 0, 0);
        cmd->endRenderPass();
    }
    ColorAttachment ca;
    ca.texture = dst;
    ca.load = LoadOp::DontCare;
    ca.store = StoreOp::Store;
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.width = dstWidth;
    rp.height = dstHeight;
    rp.debugName = "post_composite";
    cmd->beginRenderPass(rp);
    cmd->setPipeline(m_psoComposite);
    cmd->setBindGroup(0, u.params.x > 0.0f ? m_compositeGroup[ring] : m_downGroup[ring]); // khong bloom: glow khong doc
    cmd->setVertexBuffer(0, m_vb);
    cmd->draw(6, 1, 0, 0);
    cmd->endRenderPass();
    cmd->popDebugGroup();
}

} // namespace te::renderer
