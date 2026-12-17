#include "triangle_app.h"

#include "compiled/triangle_frag.glsl.h"
#include "compiled/triangle_frag.msl.h"
#include "compiled/triangle_frag.spv.h"
#include "compiled/triangle_vert.glsl.h"
#include "compiled/triangle_vert.msl.h"
#include "compiled/triangle_vert.spv.h"
#include "sample_util.h"

#include <te/platform/platform.h>

#include <cstdio>
#include <cstring>

using namespace te;
using namespace te::rhi;

namespace {

struct Vertex {
    float2 pos;
    u8 color[4];
};
struct FrameUbo {
    float4x4 viewProj;
    float4 timeParams;
};
struct ObjectUbo {
    float4x4 model;
};

} // namespace

bool TriangleApp::init(Device* dev) {
    m_dev = dev;
    const DeviceCaps& caps = dev->caps();

    const Vertex verts[3] = {
        {{0.0f, 0.6f}, {255, 60, 60, 255}},
        {{-0.6f, -0.5f}, {60, 255, 60, 255}},
        {{0.6f, -0.5f}, {60, 60, 255, 255}},
    };
    BufferDesc vbd;
    vbd.size = sizeof(verts);
    vbd.usage = BufferUsage::Vertex | BufferUsage::TransferDst;
    vbd.memory = MemoryUsage::GpuOnly; // test duong staging
    vbd.debugName = "triangle_vb";
    m_vb = dev->createBuffer(vbd, Span<const u8>(reinterpret_cast<const u8*>(verts), sizeof(verts)));

    const u32 align = caps.uniformBufferAlignment;
    m_frameUboStride = alignUp(static_cast<u32>(sizeof(FrameUbo)), align);
    m_objectUboStride = alignUp(static_cast<u32>(sizeof(ObjectUbo)), align);
    BufferDesc ubd;
    ubd.size = static_cast<u64>(m_frameUboStride) + static_cast<u64>(m_objectUboStride) * kObjects;
    ubd.usage = BufferUsage::Uniform;
    ubd.memory = MemoryUsage::CpuToGpu;
    ubd.debugName = "ubo_ring";
    for (u32 i = 0; i < kSlots; ++i) {
        m_ubo[i] = dev->createBuffer(ubd); // 1 UBO moi frame-in-flight
    }

    ShaderDesc vsd;
    vsd.stage = ShaderStage::Vertex;
    vsd.bytecode = sample::shaderFor(dev->caps().backend, TE_SHADER_PAIR(triangle_vert));
    vsd.debugName = "triangle.vert";
    ShaderDesc fsd;
    fsd.stage = ShaderStage::Fragment;
    fsd.bytecode = sample::shaderFor(dev->caps().backend, TE_SHADER_PAIR(triangle_frag));
    fsd.debugName = "triangle.frag";
    m_vs = dev->createShader(vsd);
    m_fs = dev->createShader(fsd);

    constexpr u8 kVertexStage = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Vertex));
    const BindGroupLayoutEntry frameEntries[] = {{0, BindingType::UniformBuffer, 1, kVertexStage}};
    const BindGroupLayoutEntry objectEntries[] = {{0, BindingType::UniformBufferDynamic, 1, kVertexStage}};
    BindGroupLayoutDesc frameLd;
    frameLd.entries = Span<const BindGroupLayoutEntry>(frameEntries, 1);
    frameLd.debugName = "set0_frame";
    BindGroupLayoutDesc objectLd;
    objectLd.entries = Span<const BindGroupLayoutEntry>(objectEntries, 1);
    objectLd.debugName = "set3_object";
    m_frameLayout = dev->createBindGroupLayout(frameLd);
    m_emptyLayout = dev->createBindGroupLayout(BindGroupLayoutDesc{});
    m_objectLayout = dev->createBindGroupLayout(objectLd);

    for (u32 i = 0; i < kSlots; ++i) {
        BindGroupEntry fe;
        fe.binding = 0;
        fe.buffer = m_ubo[i];
        fe.bufferOffset = 0;
        fe.bufferRange = sizeof(FrameUbo);
        BindGroupDesc fgd;
        fgd.layout = m_frameLayout;
        fgd.entries = Span<const BindGroupEntry>(&fe, 1);
        m_frameGroup[i] = dev->createBindGroup(fgd);
        BindGroupEntry oe;
        oe.binding = 0;
        oe.buffer = m_ubo[i];
        oe.bufferOffset = m_frameUboStride; // base; dynamic offset cong them
        oe.bufferRange = sizeof(ObjectUbo);
        BindGroupDesc ogd;
        ogd.layout = m_objectLayout;
        ogd.entries = Span<const BindGroupEntry>(&oe, 1);
        m_objectGroup[i] = dev->createBindGroup(ogd);
    }

    const VertexBinding bindings[] = {{static_cast<u32>(sizeof(Vertex)), false}};
    const VertexAttribute attrs[] = {{0, 0, Format::RG32_FLOAT, 0}, {1, 0, Format::RGBA8_UNORM, 8}};
    const BindGroupLayoutHandle layouts[] = {m_frameLayout, m_emptyLayout, m_emptyLayout, m_objectLayout};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    RenderPipelineDesc pd;
    pd.vertex = m_vs;
    pd.fragment = m_fs;
    pd.vertexBindings = Span<const VertexBinding>(bindings, 1);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, 2);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 4);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::Undefined;
    pd.depthStencil.depthTest = false;
    pd.depthStencil.depthWrite = false;
    pd.cullMode = CullMode::None;
    pd.debugName = "triangle_pso";
    m_pso = dev->createRenderPipeline(pd);
    if (!m_pso.isValid()) {
        TE_LOG_ERROR("sample", "Khong tao duoc pipeline");
        return false;
    }
    return true;
}

void TriangleApp::shutdown() {
    if (!m_dev) {
        return;
    }
    m_dev->waitIdle();
    for (u32 i = 0; i < kSlots; ++i) {
        m_dev->destroyBindGroup(m_frameGroup[i]);
        m_dev->destroyBindGroup(m_objectGroup[i]);
        m_dev->destroyBuffer(m_ubo[i]);
    }
    m_dev->destroyPipeline(m_pso);
    m_dev->destroyBindGroupLayout(m_frameLayout);
    m_dev->destroyBindGroupLayout(m_emptyLayout);
    m_dev->destroyBindGroupLayout(m_objectLayout);
    m_dev->destroyShader(m_vs);
    m_dev->destroyShader(m_fs);
    m_dev->destroyBuffer(m_vb);
    m_dev = nullptr;
}

void TriangleApp::render(u32 width, u32 height, f32 t) {
    Device* dev = m_dev;
    const f32 aspect = static_cast<f32>(width) / static_cast<f32>(height ? height : 1u);

    u8* mapped = static_cast<u8*>(dev->mapBuffer(m_ubo[m_slot]));
    FrameUbo fu;
    fu.viewProj = surfaceRotationMatrix(dev->surfaceTransform()) * float4x4::orthographic(-aspect, aspect, -1.0f, 1.0f, -1.0f, 1.0f);
    fu.timeParams = float4(t, 0, 0, 0);
    std::memcpy(mapped, &fu, sizeof(fu));
    for (u32 i = 0; i < kObjects; ++i) {
        ObjectUbo ou;
        const f32 angle = t * (0.6f + 0.3f * static_cast<f32>(i)) + static_cast<f32>(i) * 2.0944f;
        const float3 pos{0.9f * aspect * 0.6f * te::cos(angle), 0.5f * te::sin(angle), 0.0f};
        ou.model = float4x4::trs(pos, quat::fromAxisAngle(float3::unitZ(), angle * 1.5f), float3(0.35f));
        std::memcpy(mapped + m_frameUboStride + static_cast<usize>(i) * m_objectUboStride, &ou, sizeof(ou));
    }
    dev->unmapBuffer(m_ubo[m_slot]);

    CommandList* cmd = dev->beginCommandList();
    ColorAttachment ca;
    ca.texture = dev->swapchainTexture();
    ca.load = LoadOp::Clear;
    ca.store = StoreOp::Store;
    ca.clear.color[0] = 0.06f;
    ca.clear.color[1] = 0.07f;
    ca.clear.color[2] = 0.10f;
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.width = width;
    rp.height = height;
    rp.debugName = "main";
    cmd->pushDebugGroup("triangle");
    cmd->beginRenderPass(rp);
    cmd->setPipeline(m_pso);
    cmd->setBindGroup(0, m_frameGroup[m_slot]);
    cmd->setVertexBuffer(0, m_vb);
    for (u32 i = 0; i < kObjects; ++i) {
        const u32 dyn = i * m_objectUboStride;
        cmd->setBindGroup(3, m_objectGroup[m_slot], Span<const u32>(&dyn, 1));
        cmd->draw(3);
    }
    cmd->endRenderPass();
    cmd->popDebugGroup();
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
    m_slot = (m_slot + 1) % kSlots;
}

bool TriangleApp::saveScreenshotPpm(const char* path) {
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
