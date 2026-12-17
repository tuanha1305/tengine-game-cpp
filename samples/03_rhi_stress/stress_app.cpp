#include "stress_app.h"

#include "compiled/stress_dynamic_vert.glsl.h"
#include "compiled/stress_dynamic_vert.msl.h"
#include "compiled/stress_dynamic_vert.spv.h"
#include "compiled/stress_frag.glsl.h"
#include "compiled/stress_frag.msl.h"
#include "compiled/stress_frag.spv.h"
#include "compiled/stress_instanced_vert.glsl.h"
#include "compiled/stress_instanced_vert.msl.h"
#include "compiled/stress_instanced_vert.spv.h"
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
};
struct FrameUbo {
    float4x4 viewProj;
    float4 lightDir;
};
// Du lieu 1 object: dung chung cho dynamic UBO (1 ban ghi / offset) va per-instance vertex buffer.
struct InstanceData {
    float3x4 world;
    float4 color;
};
static_assert(sizeof(InstanceData) == 64, "InstanceData phai 64 byte (khop shader)");

constexpr f32 kSpacing = 1.0f;
constexpr f32 kCubeScale = 0.45f;

// Cube 24 dinh (normal rieng moi mat), 36 index CCW nhin tu ngoai.
void buildCube(Vertex* v, u16* idx) {
    const float3 n[6] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
    const float3 t[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}};
    for (u32 f = 0; f < 6; ++f) {
        const float3 b = cross(n[f], t[f]);
        const f32 sx[4] = {-1, 1, 1, -1};
        const f32 sy[4] = {-1, -1, 1, 1};
        for (u32 k = 0; k < 4; ++k) {
            v[f * 4 + k].pos = (n[f] + t[f] * sx[k] + b * sy[k]) * 0.5f;
            v[f * 4 + k].normal = n[f];
        }
        const u16 base = static_cast<u16>(f * 4);
        const u16 quad[6] = {0, 1, 2, 0, 2, 3};
        for (u32 k = 0; k < 6; ++k) {
            idx[f * 6 + k] = static_cast<u16>(base + quad[k]);
        }
    }
}

// HSV -> RGB don gian cho mau theo vi tri.
float4 hueColor(f32 h) {
    h = h - static_cast<f32>(static_cast<i32>(h));
    const f32 r = clamp(te::abs(h * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
    const f32 g = clamp(2.0f - te::abs(h * 6.0f - 2.0f), 0.0f, 1.0f);
    const f32 b = clamp(2.0f - te::abs(h * 6.0f - 4.0f), 0.0f, 1.0f);
    return {0.25f + 0.75f * r, 0.25f + 0.75f * g, 0.25f + 0.75f * b, 1.0f};
}

constexpr u8 kVS = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Vertex));
constexpr u8 kFS = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment));

} // namespace

const char* stressModeName(StressMode m) {
    switch (m) {
    case StressMode::DynamicUbo: return "dynamic";
    case StressMode::Instanced: return "instanced";
    case StressMode::Indirect: return "indirect";
    default: return "?";
    }
}

void StressBench::report(StressMode m, u32 objects) const {
    const Acc& a = acc[static_cast<u32>(m)];
    if (a.frames == 0) {
        TE_LOG_INFO("stress", "%-9s | %u object | khong co frame (bo qua)", stressModeName(m), objects);
        return;
    }
    const f64 n = static_cast<f64>(a.frames);
    TE_LOG_INFO("stress", "%-9s | %5u obj | %5u draw | frame %6.2f ms (max %6.2f) | update %5.2f ms | record %5.2f ms | %6.1f fps | %u frame",
                stressModeName(m), objects, a.drawCalls, a.frameMs / n, a.maxFrameMs, a.updateMs / n, a.recordMs / n,
                1000.0 * n / a.frameMs, a.frames);
}

bool StressApp::init(Device* dev, u32 objectCount) {
    m_dev = dev;
    m_count = objectCount ? objectCount : 1;
    m_grid = 1;
    while (m_grid * m_grid < m_count) {
        ++m_grid;
    }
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

    // --- indirect args: tinh (firstInstance = i), chi tao khi GPU ho tro firstInstance ---
    if (caps.indirectFirstInstance) {
        Vector<DrawIndexedIndirectArgs> args(systemAllocator(), MemTag::Game);
        args.resize(m_count);
        for (u32 i = 0; i < m_count; ++i) {
            args[i].indexCount = m_indexCount;
            args[i].instanceCount = 1;
            args[i].firstInstance = i;
        }
        BufferDesc ad;
        ad.size = static_cast<u64>(sizeof(DrawIndexedIndirectArgs)) * m_count;
        ad.usage = BufferUsage::Indirect | BufferUsage::TransferDst;
        ad.debugName = "indirect_args";
        m_indirect = dev->createBuffer(ad, Span<const u8>(reinterpret_cast<const u8*>(args.data()), ad.size));
    }

    // --- buffer per-frame (ring kSlots): frame UBO, object dynamic UBO, instance VB ---
    m_objectStride = alignUp(static_cast<u32>(sizeof(InstanceData)), caps.uniformBufferAlignment);
    for (u32 i = 0; i < kSlots; ++i) {
        BufferDesc fd;
        fd.size = sizeof(FrameUbo);
        fd.usage = BufferUsage::Uniform;
        fd.memory = MemoryUsage::CpuToGpu;
        fd.debugName = "frame_ubo";
        m_frameUbo[i] = dev->createBuffer(fd);
        BufferDesc od;
        od.size = static_cast<u64>(m_objectStride) * m_count;
        od.usage = BufferUsage::Uniform;
        od.memory = MemoryUsage::CpuToGpu;
        od.debugName = "object_ubo";
        m_objectUbo[i] = dev->createBuffer(od);
        BufferDesc id;
        id.size = static_cast<u64>(sizeof(InstanceData)) * m_count;
        id.usage = BufferUsage::Vertex;
        id.memory = MemoryUsage::CpuToGpu;
        id.debugName = "instance_vb";
        m_instanceVb[i] = dev->createBuffer(id);
    }

    // --- shaders ---
    ShaderDesc sd;
    sd.stage = ShaderStage::Vertex;
    sd.bytecode = sample::shaderFor(caps.backend, TE_SHADER_PAIR(stress_dynamic_vert));
    sd.debugName = "stress_dynamic.vert";
    m_vsDynamic = dev->createShader(sd);
    sd.bytecode = sample::shaderFor(caps.backend, TE_SHADER_PAIR(stress_instanced_vert));
    sd.debugName = "stress_instanced.vert";
    m_vsInstanced = dev->createShader(sd);
    sd.stage = ShaderStage::Fragment;
    sd.bytecode = sample::shaderFor(caps.backend, TE_SHADER_PAIR(stress_frag));
    sd.debugName = "stress.frag";
    m_fs = dev->createShader(sd);

    // --- layouts + bind groups ---
    const BindGroupLayoutEntry frameEntries[] = {{0, BindingType::UniformBuffer, 1, static_cast<u8>(kVS | kFS)}};
    const BindGroupLayoutEntry objectEntries[] = {{0, BindingType::UniformBufferDynamic, 1, kVS}};
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(frameEntries, 1);
    ld.debugName = "set0_frame";
    m_frameLayout = dev->createBindGroupLayout(ld);
    m_emptyLayout = dev->createBindGroupLayout(BindGroupLayoutDesc{});
    ld.entries = Span<const BindGroupLayoutEntry>(objectEntries, 1);
    ld.debugName = "set3_object";
    m_objectLayout = dev->createBindGroupLayout(ld);
    for (u32 i = 0; i < kSlots; ++i) {
        BindGroupEntry fe;
        fe.binding = 0;
        fe.buffer = m_frameUbo[i];
        fe.bufferRange = sizeof(FrameUbo);
        BindGroupDesc gd;
        gd.layout = m_frameLayout;
        gd.entries = Span<const BindGroupEntry>(&fe, 1);
        gd.debugName = "frame";
        m_frameGroup[i] = dev->createBindGroup(gd);
        BindGroupEntry oe;
        oe.binding = 0;
        oe.buffer = m_objectUbo[i];
        oe.bufferRange = sizeof(InstanceData);
        gd.layout = m_objectLayout;
        gd.entries = Span<const BindGroupEntry>(&oe, 1);
        gd.debugName = "object";
        m_objectGroup[i] = dev->createBindGroup(gd);
    }

    // --- pipelines ---
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    RenderPipelineDesc pd;
    pd.fragment = m_fs;
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::D32_FLOAT;
    pd.depthStencil.depthTest = true;
    pd.depthStencil.depthWrite = true;
    pd.depthStencil.depthCompare = CompareOp::GreaterEqual; // reverse-Z
    pd.cullMode = CullMode::Back;
    pd.frontFace = FrontFace::CCW;

    const VertexBinding dynBindings[] = {{static_cast<u32>(sizeof(Vertex)), false}};
    const VertexAttribute dynAttrs[] = {{0, 0, Format::RGB32_FLOAT, 0}, {1, 0, Format::RGB32_FLOAT, 12}};
    const BindGroupLayoutHandle dynLayouts[] = {m_frameLayout, m_emptyLayout, m_emptyLayout, m_objectLayout};
    pd.vertex = m_vsDynamic;
    pd.vertexBindings = Span<const VertexBinding>(dynBindings, 1);
    pd.vertexAttributes = Span<const VertexAttribute>(dynAttrs, 2);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(dynLayouts, 4);
    pd.debugName = "stress_dynamic_pso";
    m_psoDynamic = dev->createRenderPipeline(pd);

    const VertexBinding instBindings[] = {{static_cast<u32>(sizeof(Vertex)), false},
                                          {static_cast<u32>(sizeof(InstanceData)), true}};
    const VertexAttribute instAttrs[] = {{0, 0, Format::RGB32_FLOAT, 0},   {1, 0, Format::RGB32_FLOAT, 12},
                                         {2, 1, Format::RGBA32_FLOAT, 0},  {3, 1, Format::RGBA32_FLOAT, 16},
                                         {4, 1, Format::RGBA32_FLOAT, 32}, {5, 1, Format::RGBA32_FLOAT, 48}};
    const BindGroupLayoutHandle instLayouts[] = {m_frameLayout};
    pd.vertex = m_vsInstanced;
    pd.vertexBindings = Span<const VertexBinding>(instBindings, 2);
    pd.vertexAttributes = Span<const VertexAttribute>(instAttrs, 6);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(instLayouts, 1);
    pd.debugName = "stress_instanced_pso";
    m_psoInstanced = dev->createRenderPipeline(pd);

    if (!m_psoDynamic.isValid() || !m_psoInstanced.isValid()) {
        TE_LOG_ERROR("sample", "Khong tao duoc pipeline");
        return false;
    }
    TE_LOG_INFO("stress", "%u object (grid %ux%u), dynamic UBO stride %u, indirect %s/firstInstance %s", m_count,
                m_grid, m_grid, m_objectStride, caps.indirectDraw ? "co" : "khong", caps.indirectFirstInstance ? "co" : "khong");
    return true;
}

bool StressApp::modeSupported(StressMode m) const {
    return m != StressMode::Indirect || m_indirect.isValid();
}

void StressApp::ensureDepth(u32 w, u32 h) {
    if (m_depth.isValid() && m_depthW == w && m_depthH == h) {
        return;
    }
    if (m_depth.isValid()) {
        m_dev->destroyTexture(m_depth);
    }
    TextureDesc dd;
    dd.format = Format::D32_FLOAT;
    dd.width = w;
    dd.height = h;
    dd.usage = TextureUsage::DepthStencil | TextureUsage::Transient;
    dd.debugName = "depth";
    m_depth = m_dev->createTexture(dd);
    m_depthW = w;
    m_depthH = h;
}

void StressApp::shutdown() {
    if (!m_dev) {
        return;
    }
    m_dev->waitIdle();
    for (u32 i = 0; i < kSlots; ++i) {
        m_dev->destroyBindGroup(m_frameGroup[i]);
        m_dev->destroyBindGroup(m_objectGroup[i]);
        m_dev->destroyBuffer(m_frameUbo[i]);
        m_dev->destroyBuffer(m_objectUbo[i]);
        m_dev->destroyBuffer(m_instanceVb[i]);
    }
    m_dev->destroyPipeline(m_psoDynamic);
    m_dev->destroyPipeline(m_psoInstanced);
    m_dev->destroyBindGroupLayout(m_frameLayout);
    m_dev->destroyBindGroupLayout(m_emptyLayout);
    m_dev->destroyBindGroupLayout(m_objectLayout);
    m_dev->destroyShader(m_vsDynamic);
    m_dev->destroyShader(m_vsInstanced);
    m_dev->destroyShader(m_fs);
    if (m_depth.isValid()) {
        m_dev->destroyTexture(m_depth);
    }
    if (m_indirect.isValid()) {
        m_dev->destroyBuffer(m_indirect);
    }
    m_dev->destroyBuffer(m_ib);
    m_dev->destroyBuffer(m_vb);
    m_dev = nullptr;
}

// Ghi N transform vao dst voi stride cho truoc (UBO: align caps; VB: 64). Song cao do + xoay theo thoi gian.
void StressApp::writeInstances(u8* dst, u32 stride, f32 t) {
    const f32 half = static_cast<f32>(m_grid - 1) * kSpacing * 0.5f;
    const float3 axis = normalize(float3(0.3f, 1.0f, 0.2f));
    for (u32 i = 0; i < m_count; ++i) {
        const u32 gx = i % m_grid;
        const u32 gz = i / m_grid;
        const f32 x = static_cast<f32>(gx) * kSpacing - half;
        const f32 z = static_cast<f32>(gz) * kSpacing - half;
        const f32 y = 0.6f * te::sin(x * 0.35f + t * 1.5f) * te::cos(z * 0.35f + t);
        InstanceData d;
        d.world = float3x4::trs(float3(x, y, z), quat::fromAxisAngle(axis, t + static_cast<f32>(i) * 0.01f),
                                float3(kCubeScale));
        d.color = hueColor(static_cast<f32>(gx + gz) / static_cast<f32>(2 * m_grid) + 0.1f * y);
        std::memcpy(dst + static_cast<usize>(i) * stride, &d, sizeof(d));
    }
}

void StressApp::render(u32 width, u32 height, f32 t) {
    Device* dev = m_dev;
    { // depth theo kich thuoc that cua swapchain image (pre-rotation co the la H x W)
        u32 sw = 0, sh = 0;
        dev->swapchainSize(sw, sh);
        ensureDepth(sw ? sw : width, sh ? sh : height);
    }
    const f32 aspect = static_cast<f32>(width) / static_cast<f32>(height ? height : 1u);
    const bool dynamic = m_mode == StressMode::DynamicUbo;

    // --- update ---
    Stopwatch sw;
    {
        FrameUbo fu;
        const f32 extent = static_cast<f32>(m_grid) * kSpacing;
        const f32 dist = extent * 0.9f + 3.0f;
        const float3 center(0, 0, 0);
        const float3 eye{center.x + dist * 0.55f * te::cos(t * 0.15f), extent * 0.5f + 3.0f, center.z + dist * 0.55f * te::sin(t * 0.15f)};
        const float4x4 view = float4x4::lookAt(eye, center, float3(0, 1, 0));
        const float4x4 proj = float4x4::perspectiveReverseZInfinite(radians(55.0f), aspect, 0.1f);
        fu.viewProj = surfaceRotationMatrix(dev->surfaceTransform()) * proj * view; // pre-rotation (Android)
        fu.lightDir = float4(normalize(float3(0.4f, 1.0f, 0.3f)), 0.3f);
        std::memcpy(dev->mapBuffer(m_frameUbo[m_slot]), &fu, sizeof(fu));
        dev->unmapBuffer(m_frameUbo[m_slot]);

        const BufferHandle target = dynamic ? m_objectUbo[m_slot] : m_instanceVb[m_slot];
        writeInstances(static_cast<u8*>(dev->mapBuffer(target)), dynamic ? m_objectStride : sizeof(InstanceData), t);
        dev->unmapBuffer(target);
    }
    m_stats.updateMs = sw.elapsedMs();

    // --- record ---
    sw.reset();
    const u32 drawsBefore = dev->stats().drawCalls;
    CommandList* cmd = dev->beginCommandList();
    ColorAttachment ca;
    ca.texture = dev->swapchainTexture();
    ca.load = LoadOp::Clear;
    ca.store = StoreOp::Store;
    ca.clear.color[0] = 0.08f;
    ca.clear.color[1] = 0.09f;
    ca.clear.color[2] = 0.12f;
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.depth.texture = m_depth;
    rp.depth.load = LoadOp::Clear;
    rp.depth.store = StoreOp::DontCare;
    rp.depth.clear.depth = 0.0f;
    rp.width = width;
    rp.height = height;
    rp.debugName = "stress";
    cmd->pushDebugGroup(stressModeName(m_mode));
    cmd->beginRenderPass(rp);
    cmd->setPipeline(dynamic ? m_psoDynamic : m_psoInstanced); // setPipeline truoc setBindGroup
    cmd->setBindGroup(0, m_frameGroup[m_slot]);
    cmd->setVertexBuffer(0, m_vb);
    cmd->setIndexBuffer(m_ib, IndexFormat::U16);
    if (!dynamic) {
        cmd->setVertexBuffer(1, m_instanceVb[m_slot]);
    }
    switch (m_mode) {
    case StressMode::DynamicUbo:
        for (u32 i = 0; i < m_count; ++i) {
            const u32 dyn = i * m_objectStride;
            cmd->setBindGroup(3, m_objectGroup[m_slot], Span<const u32>(&dyn, 1));
            cmd->drawIndexed(m_indexCount);
        }
        break;
    case StressMode::Instanced: cmd->drawIndexed(m_indexCount, m_count); break;
    case StressMode::Indirect:
        cmd->drawIndexedIndirect(m_indirect, 0, m_count, sizeof(DrawIndexedIndirectArgs));
        break;
    default: break;
    }
    cmd->endRenderPass();
    cmd->popDebugGroup();
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
    m_stats.recordMs = sw.elapsedMs();
    m_stats.drawCalls = dev->stats().drawCalls - drawsBefore;
    m_slot = (m_slot + 1) % kSlots;
}

bool StressApp::saveScreenshotPpm(const char* path) {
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
