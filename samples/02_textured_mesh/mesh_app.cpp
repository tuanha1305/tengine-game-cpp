#include "mesh_app.h"

#include "compiled/textured_frag.glsl.h"
#include "compiled/textured_frag.msl.h"
#include "compiled/textured_frag.spv.h"
#include "compiled/textured_vert.glsl.h"
#include "compiled/textured_vert.msl.h"
#include "compiled/textured_vert.spv.h"
#include "sample_util.h"

#include <te/platform/platform.h>

#include <cstdio>
#include <cstring>

using namespace te;
using namespace te::rhi;

namespace {

struct Vertex {
    float3 pos;
    float3 normal;
    float2 uv;
    u8 color[4];
};
struct FrameUbo {
    float4x4 viewProj;
    float4 lightDir;
    float4 timeParams;
};
struct ObjectUbo {
    float4x4 model;
};

constexpr u32 kTexSize = 128;

// Cube 24 dinh (moi mat 4 dinh, normal rieng), 36 index, CCW nhin tu ngoai (right-handed, Y up).
void buildCube(Vertex* v, u16* idx) {
    const float3 n[6] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
    const float3 t[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}};
    const u8 colors[6][4] = {{255, 255, 255, 255}, {255, 200, 200, 255}, {200, 255, 200, 255},
                             {200, 200, 255, 255}, {255, 255, 180, 255}, {180, 255, 255, 255}};
    for (u32 f = 0; f < 6; ++f) {
        const float3 b = cross(n[f], t[f]); // bitangent
        const float2 uvs[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        const f32 sx[4] = {-1, 1, 1, -1};
        const f32 sy[4] = {-1, -1, 1, 1};
        for (u32 k = 0; k < 4; ++k) {
            Vertex& o = v[f * 4 + k];
            o.pos = (n[f] + t[f] * sx[k] + b * sy[k]) * 0.5f;
            o.normal = n[f];
            o.uv = uvs[k];
            std::memcpy(o.color, colors[f], 4);
        }
        const u16 base = static_cast<u16>(f * 4);
        const u16 quad[6] = {0, 1, 2, 0, 2, 3};
        for (u32 k = 0; k < 6; ++k) {
            idx[f * 6 + k] = static_cast<u16>(base + quad[k]);
        }
    }
}

} // namespace

bool MeshApp::init(Device* dev) {
    m_dev = dev;
    const DeviceCaps& caps = dev->caps();

    // --- mesh ---
    Vertex verts[24];
    u16 indices[36];
    buildCube(verts, indices);
    m_indexCount = 36;
    BufferDesc vbd;
    vbd.size = sizeof(verts);
    vbd.usage = BufferUsage::Vertex | BufferUsage::TransferDst;
    vbd.debugName = "cube_vb";
    m_vb = dev->createBuffer(vbd, Span<const u8>(reinterpret_cast<const u8*>(verts), sizeof(verts)));
    BufferDesc ibd;
    ibd.size = sizeof(indices);
    ibd.usage = BufferUsage::Index | BufferUsage::TransferDst;
    ibd.debugName = "cube_ib";
    m_ib = dev->createBuffer(ibd, Span<const u8>(reinterpret_cast<const u8*>(indices), sizeof(indices)));

    // --- texture: checkerboard RGBA8, upload qua staging + copyBufferToTexture o frame dau ---
    Vector<u8> pixels(systemAllocator(), MemTag::Game);
    pixels.resize(static_cast<usize>(kTexSize) * kTexSize * 4);
    for (u32 y = 0; y < kTexSize; ++y) {
        for (u32 x = 0; x < kTexSize; ++x) {
            const bool a = ((x / 16) + (y / 16)) & 1;
            u8* p = &pixels[(static_cast<usize>(y) * kTexSize + x) * 4];
            p[0] = a ? 230 : 40;
            p[1] = a ? 180 : 90;
            p[2] = a ? 60 : 160;
            p[3] = 255;
            if (x < 2 || y < 2 || x >= kTexSize - 2 || y >= kTexSize - 2) { // vien de thay ro UV
                p[0] = p[1] = p[2] = 255;
            }
        }
    }
    TextureDesc td;
    td.format = Format::RGBA8_UNORM;
    td.width = td.height = kTexSize;
    td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
    td.debugName = "checker";
    m_albedo = dev->createTexture(td);
    BufferDesc sbd;
    sbd.size = pixels.size();
    sbd.usage = BufferUsage::TransferSrc;
    sbd.memory = MemoryUsage::CpuToGpu;
    sbd.debugName = "checker_staging";
    m_staging = dev->createBuffer(sbd, Span<const u8>(pixels.data(), pixels.size()));

    SamplerDesc smd;
    smd.addressU = smd.addressV = AddressMode::Repeat;
    m_sampler = dev->createSampler(smd);

    // --- UBO ring ---
    const u32 align = caps.uniformBufferAlignment;
    m_frameUboStride = alignUp(static_cast<u32>(sizeof(FrameUbo)), align);
    m_objectUboStride = alignUp(static_cast<u32>(sizeof(ObjectUbo)), align);
    BufferDesc ubd;
    ubd.size = static_cast<u64>(m_frameUboStride) + static_cast<u64>(m_objectUboStride) * kObjects;
    ubd.usage = BufferUsage::Uniform;
    ubd.memory = MemoryUsage::CpuToGpu;
    ubd.debugName = "ubo_ring";
    for (u32 i = 0; i < kSlots; ++i) {
        m_ubo[i] = dev->createBuffer(ubd);
    }

    // --- shaders ---
    ShaderDesc vsd;
    vsd.stage = ShaderStage::Vertex;
    vsd.bytecode = sample::shaderFor(caps.backend, TE_SHADER_PAIR(textured_vert));
    vsd.debugName = "textured.vert";
    ShaderDesc fsd;
    fsd.stage = ShaderStage::Fragment;
    fsd.bytecode = sample::shaderFor(caps.backend, TE_SHADER_PAIR(textured_frag));
    fsd.debugName = "textured.frag";
    m_vs = dev->createShader(vsd);
    m_fs = dev->createShader(fsd);

    // --- layouts ---
    constexpr u8 kVS = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Vertex));
    constexpr u8 kFS = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment));
    const BindGroupLayoutEntry frameEntries[] = {{0, BindingType::UniformBuffer, 1, static_cast<u8>(kVS | kFS)}};
    const BindGroupLayoutEntry materialEntries[] = {{0, BindingType::SampledTexture, 1, kFS},
                                                    {1, BindingType::Sampler, 1, kFS}};
    const BindGroupLayoutEntry objectEntries[] = {{0, BindingType::UniformBufferDynamic, 1, kVS}};
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(frameEntries, 1);
    ld.debugName = "set0_frame";
    m_frameLayout = dev->createBindGroupLayout(ld);
    ld.entries = Span<const BindGroupLayoutEntry>(materialEntries, 2);
    ld.debugName = "set1_material";
    m_materialLayout = dev->createBindGroupLayout(ld);
    m_emptyLayout = dev->createBindGroupLayout(BindGroupLayoutDesc{});
    ld.entries = Span<const BindGroupLayoutEntry>(objectEntries, 1);
    ld.debugName = "set3_object";
    m_objectLayout = dev->createBindGroupLayout(ld);

    // --- bind groups ---
    for (u32 i = 0; i < kSlots; ++i) {
        BindGroupEntry fe;
        fe.binding = 0;
        fe.buffer = m_ubo[i];
        fe.bufferRange = sizeof(FrameUbo);
        BindGroupDesc gd;
        gd.layout = m_frameLayout;
        gd.entries = Span<const BindGroupEntry>(&fe, 1);
        gd.debugName = "frame";
        m_frameGroup[i] = dev->createBindGroup(gd);
        BindGroupEntry oe;
        oe.binding = 0;
        oe.buffer = m_ubo[i];
        oe.bufferOffset = m_frameUboStride;
        oe.bufferRange = sizeof(ObjectUbo);
        gd.layout = m_objectLayout;
        gd.entries = Span<const BindGroupEntry>(&oe, 1);
        gd.debugName = "object";
        m_objectGroup[i] = dev->createBindGroup(gd);
    }
    BindGroupEntry me[2];
    me[0].binding = 0;
    me[0].texture = m_albedo;
    me[1].binding = 1;
    me[1].sampler = m_sampler;
    BindGroupDesc mgd;
    mgd.layout = m_materialLayout;
    mgd.entries = Span<const BindGroupEntry>(me, 2);
    mgd.debugName = "material";
    m_materialGroup = dev->createBindGroup(mgd);

    // --- pipeline ---
    const VertexBinding bindings[] = {{static_cast<u32>(sizeof(Vertex)), false}};
    const VertexAttribute attrs[] = {{0, 0, Format::RGB32_FLOAT, 0},
                                     {1, 0, Format::RGB32_FLOAT, 12},
                                     {2, 0, Format::RG32_FLOAT, 24},
                                     {3, 0, Format::RGBA8_UNORM, 32}};
    const BindGroupLayoutHandle layouts[] = {m_frameLayout, m_materialLayout, m_emptyLayout, m_objectLayout};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    RenderPipelineDesc pd;
    pd.vertex = m_vs;
    pd.fragment = m_fs;
    pd.vertexBindings = Span<const VertexBinding>(bindings, 1);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, 4);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 4);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::D32_FLOAT;
    pd.depthStencil.depthTest = true;
    pd.depthStencil.depthWrite = true;
    pd.depthStencil.depthCompare = CompareOp::GreaterEqual; // reverse-Z
    pd.cullMode = CullMode::Back;
    pd.frontFace = FrontFace::CCW;
    pd.debugName = "textured_pso";
    m_pso = dev->createRenderPipeline(pd);
    if (!m_pso.isValid()) {
        TE_LOG_ERROR("sample", "Khong tao duoc pipeline");
        return false;
    }
    return true;
}

void MeshApp::ensureDepth(u32 w, u32 h) {
    if (m_depth.isValid() && m_depthW == w && m_depthH == h) {
        return;
    }
    if (m_depth.isValid()) {
        m_dev->destroyTexture(m_depth); // xoa tre: frame truoc van an toan
    }
    TextureDesc dd;
    dd.format = Format::D32_FLOAT;
    dd.width = w;
    dd.height = h;
    dd.usage = TextureUsage::DepthStencil | TextureUsage::Transient; // memoryless tren TBDR
    dd.debugName = "depth";
    m_depth = m_dev->createTexture(dd);
    m_depthW = w;
    m_depthH = h;
}

void MeshApp::shutdown() {
    if (!m_dev) {
        return;
    }
    m_dev->waitIdle();
    for (u32 i = 0; i < kSlots; ++i) {
        m_dev->destroyBindGroup(m_frameGroup[i]);
        m_dev->destroyBindGroup(m_objectGroup[i]);
        m_dev->destroyBuffer(m_ubo[i]);
    }
    m_dev->destroyBindGroup(m_materialGroup);
    m_dev->destroyPipeline(m_pso);
    m_dev->destroyBindGroupLayout(m_frameLayout);
    m_dev->destroyBindGroupLayout(m_materialLayout);
    m_dev->destroyBindGroupLayout(m_emptyLayout);
    m_dev->destroyBindGroupLayout(m_objectLayout);
    m_dev->destroyShader(m_vs);
    m_dev->destroyShader(m_fs);
    m_dev->destroySampler(m_sampler);
    m_dev->destroyTexture(m_albedo);
    if (m_depth.isValid()) {
        m_dev->destroyTexture(m_depth);
    }
    if (m_staging.isValid()) {
        m_dev->destroyBuffer(m_staging);
    }
    m_dev->destroyBuffer(m_ib);
    m_dev->destroyBuffer(m_vb);
    m_dev = nullptr;
}

void MeshApp::render(u32 width, u32 height, f32 t) {
    Device* dev = m_dev;
    { // depth theo kich thuoc that cua swapchain image (pre-rotation co the la H x W)
        u32 sw = 0, sh = 0;
        dev->swapchainSize(sw, sh);
        ensureDepth(sw ? sw : width, sh ? sh : height);
    }
    const f32 aspect = static_cast<f32>(width) / static_cast<f32>(height ? height : 1u);

    // --- UBO ---
    u8* mapped = static_cast<u8*>(dev->mapBuffer(m_ubo[m_slot]));
    FrameUbo fu;
    const float3 eye{4.5f * te::cos(t * 0.3f), 2.5f, 4.5f * te::sin(t * 0.3f)};
    const float4x4 view = float4x4::lookAt(eye, float3(0, 0, 0), float3(0, 1, 0));
    const float4x4 proj = float4x4::perspectiveReverseZInfinite(radians(60.0f), aspect, 0.1f);
    fu.viewProj = surfaceRotationMatrix(dev->surfaceTransform()) * proj * view; // pre-rotation (Android)
    fu.lightDir = float4(normalize(float3(0.4f, 1.0f, 0.3f)), 0.25f);
    fu.timeParams = float4(t, 0, 0, 0);
    std::memcpy(mapped, &fu, sizeof(fu));
    for (u32 i = 0; i < kObjects; ++i) {
        ObjectUbo ou;
        if (i == 0) { // san: cube det
            ou.model = float4x4::trs(float3(0, -0.75f, 0), quat::identity(), float3(6.0f, 0.1f, 6.0f));
        } else {
            const f32 a = t * 0.8f + static_cast<f32>(i) * (2.0f * kPi / (kObjects - 1));
            const float3 pos{1.8f * te::cos(a), 0.2f + 0.3f * te::sin(t * 1.7f + static_cast<f32>(i)), 1.8f * te::sin(a)};
            const quat rot = quat::fromAxisAngle(normalize(float3(0.3f, 1.0f, 0.2f)), t * (0.7f + 0.15f * static_cast<f32>(i)));
            ou.model = float4x4::trs(pos, rot, float3(0.7f));
        }
        std::memcpy(mapped + m_frameUboStride + static_cast<usize>(i) * m_objectUboStride, &ou, sizeof(ou));
    }
    dev->unmapBuffer(m_ubo[m_slot]);

    CommandList* cmd = dev->beginCommandList();
    if (!m_uploaded) { // upload texture 1 lan (ngoai render pass), staging xoa tre
        cmd->copyBufferToTexture(m_staging, 0, m_albedo, 0, 0);
        dev->destroyBuffer(m_staging);
        m_staging = {};
        m_uploaded = true;
    }

    ColorAttachment ca;
    ca.texture = dev->swapchainTexture();
    ca.load = LoadOp::Clear;
    ca.store = StoreOp::Store;
    ca.clear.color[0] = 0.10f;
    ca.clear.color[1] = 0.12f;
    ca.clear.color[2] = 0.16f;
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.depth.texture = m_depth;
    rp.depth.load = LoadOp::Clear;
    rp.depth.store = StoreOp::DontCare;
    rp.depth.clear.depth = 0.0f; // reverse-Z
    rp.width = width;
    rp.height = height;
    rp.debugName = "main";
    cmd->pushDebugGroup("textured_mesh");
    cmd->beginRenderPass(rp);
    cmd->setPipeline(m_pso);
    cmd->setBindGroup(0, m_frameGroup[m_slot]);
    cmd->setBindGroup(1, m_materialGroup);
    cmd->setVertexBuffer(0, m_vb);
    cmd->setIndexBuffer(m_ib, IndexFormat::U16);
    for (u32 i = 0; i < kObjects; ++i) {
        const u32 dyn = i * m_objectUboStride;
        cmd->setBindGroup(3, m_objectGroup[m_slot], Span<const u32>(&dyn, 1));
        cmd->drawIndexed(m_indexCount);
    }
    cmd->endRenderPass();
    cmd->popDebugGroup();
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
    m_slot = (m_slot + 1) % kSlots;
}

bool MeshApp::saveScreenshotPpm(const char* path) {
    Vector<u8> rgba(systemAllocator(), MemTag::Game);
    u32 w = 0, h = 0;
    if (!m_dev->readbackSwapchain(rgba, w, h)) {
        TE_LOG_ERROR("sample", "readbackSwapchain that bai");
        return false;
    }
    char header[64];
    const int hl = std::snprintf(header, sizeof(header), "P6\n%u %u\n255\n", w, h);
    Vector<u8> file(systemAllocator(), MemTag::Game);
    file.resize(static_cast<usize>(hl) + static_cast<usize>(w) * h * 3);
    std::memcpy(file.data(), header, static_cast<usize>(hl));
    u8* dst = file.data() + hl;
    for (usize i = 0; i < static_cast<usize>(w) * h; ++i) {
        dst[i * 3 + 0] = rgba[i * 4 + 0];
        dst[i * 3 + 1] = rgba[i * 4 + 1];
        dst[i * 3 + 2] = rgba[i * 4 + 2];
    }
    const bool ok = platform::writeFile(path, Span<const u8>(file.data(), file.size()));
    TE_LOG_INFO("sample", "screenshot %ux%u -> %s (%s)", w, h, path, ok ? "ok" : "LOI");
    return ok;
}
