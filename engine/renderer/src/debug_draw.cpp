#include <te/renderer/debug_draw.h>

#include "compiled/debug_frag.glsl.h"
#include "compiled/debug_frag.msl.h"
#include "compiled/debug_frag.spv.h"
#include "compiled/debug_vert.glsl.h"
#include "compiled/debug_vert.msl.h"
#include "compiled/debug_vert.spv.h"
#include "debug_font.h"

#include <te/core/log.h>
#include <te/core/math/math.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace te::renderer {

using namespace rhi;

namespace {

Span<const u8> pickBlob(Backend b, Span<const u8> spv, Span<const u8> msl, Span<const u8> glsl) {
    return b == Backend::Metal ? msl : b == Backend::Gles3 ? glsl : spv;
}

struct DebugUbo {
    float4x4 transform;
};

} // namespace

DebugDraw::~DebugDraw() {
    if (m_dev) {
        shutdown();
    }
}

bool DebugDraw::init(Device* dev, u32 framesInFlight, u32 maxVertices) {
    TE_ASSERT(!m_dev);
    m_dev = dev;
    m_maxVertices = maxVertices < 64 ? 64 : maxVertices;
    const DeviceCaps& caps = dev->caps();
    ShaderDesc vsd;
    vsd.stage = ShaderStage::Vertex;
    vsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_debug_vert_spv, k_debug_vert_spv_size),
                            Span<const u8>(k_debug_vert_msl, k_debug_vert_msl_size),
                            Span<const u8>(k_debug_vert_glsl, k_debug_vert_glsl_size));
    vsd.debugName = "debug.vert";
    ShaderDesc fsd;
    fsd.stage = ShaderStage::Fragment;
    fsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_debug_frag_spv, k_debug_frag_spv_size),
                            Span<const u8>(k_debug_frag_msl, k_debug_frag_msl_size),
                            Span<const u8>(k_debug_frag_glsl, k_debug_frag_glsl_size));
    fsd.debugName = "debug.frag";
    m_vs = dev->createShader(vsd);
    m_fs = dev->createShader(fsd);
    const BindGroupLayoutEntry le{0, BindingType::UniformBuffer, 1, 1u << static_cast<u8>(ShaderStage::Vertex)};
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(&le, 1);
    ld.debugName = "debug_layout";
    m_layout = dev->createBindGroupLayout(ld);
    if (!m_vs.isValid() || !m_fs.isValid() || !m_layout.isValid()) {
        TE_LOG_ERROR("renderer", "DebugDraw: khong tao duoc shader/layout");
        shutdown();
        return false;
    }
    // UBO: 2 ban (2D, 3D) moi slot, cach nhau theo alignment
    m_uboStride = alignUp(static_cast<u64>(sizeof(DebugUbo)), static_cast<u64>(caps.uniformBufferAlignment));
    m_slots.resize(framesInFlight ? framesInFlight : 1u);
    for (usize i = 0; i < m_slots.size(); ++i) {
        Slot& s = m_slots[i];
        BufferDesc bd;
        bd.size = static_cast<u64>(m_maxVertices) * sizeof(Vertex);
        bd.usage = BufferUsage::Vertex;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "debug_vb";
        s.vb = dev->createBuffer(bd);
        bd.size = m_uboStride * 2;
        bd.usage = BufferUsage::Uniform;
        bd.debugName = "debug_ubo";
        s.ubo = dev->createBuffer(bd);
        for (u32 k = 0; k < 2; ++k) {
            BindGroupEntry e;
            e.binding = 0;
            e.buffer = s.ubo;
            e.bufferOffset = m_uboStride * k;
            e.bufferRange = sizeof(DebugUbo);
            BindGroupDesc gd;
            gd.layout = m_layout;
            gd.entries = Span<const BindGroupEntry>(&e, 1);
            gd.debugName = k == 0 ? "debug_2d" : "debug_3d";
            (k == 0 ? s.group2d : s.group3d) = dev->createBindGroup(gd);
        }
        if (!s.vb.isValid() || !s.ubo.isValid() || !s.group2d.isValid() || !s.group3d.isValid()) {
            TE_LOG_ERROR("renderer", "DebugDraw: khong tao duoc buffer");
            shutdown();
            return false;
        }
    }
    if (!ensurePipelines()) {
        shutdown();
        return false;
    }
    m_tris2d.reserve(4096);
    m_lines3d.reserve(1024);
    return true;
}

bool DebugDraw::ensurePipelines() {
    const DeviceCaps& caps = m_dev->caps();
    const VertexBinding binding{static_cast<u32>(sizeof(Vertex)), false};
    const VertexAttribute attrs[] = {{0, 0, Format::RGB32_FLOAT, 0}, {1, 0, Format::RGBA8_UNORM, 12}};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    ct.blendEnable = true;
    ct.srcColor = BlendFactor::SrcAlpha;
    ct.dstColor = BlendFactor::OneMinusSrcAlpha;
    ct.srcAlpha = BlendFactor::One;
    ct.dstAlpha = BlendFactor::OneMinusSrcAlpha;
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
    pd.topology = PrimitiveTopology::TriangleList;
    pd.debugName = "debug_tri";
    m_psoTri = m_dev->createRenderPipeline(pd);
    pd.topology = PrimitiveTopology::LineList;
    pd.debugName = "debug_line";
    m_psoLine = m_dev->createRenderPipeline(pd);
    if (!m_psoTri.isValid() || !m_psoLine.isValid()) {
        TE_LOG_ERROR("renderer", "DebugDraw: khong tao duoc pipeline");
        return false;
    }
    return true;
}

void DebugDraw::shutdown() {
    if (!m_dev) {
        return;
    }
    for (usize i = 0; i < m_slots.size(); ++i) {
        Slot& s = m_slots[i];
        if (s.group2d.isValid()) m_dev->destroyBindGroup(s.group2d);
        if (s.group3d.isValid()) m_dev->destroyBindGroup(s.group3d);
        if (s.vb.isValid()) m_dev->destroyBuffer(s.vb);
        if (s.ubo.isValid()) m_dev->destroyBuffer(s.ubo);
    }
    m_slots.clear();
    if (m_psoTri.isValid()) m_dev->destroyPipeline(m_psoTri);
    if (m_psoLine.isValid()) m_dev->destroyPipeline(m_psoLine);
    if (m_layout.isValid()) m_dev->destroyBindGroupLayout(m_layout);
    if (m_vs.isValid()) m_dev->destroyShader(m_vs);
    if (m_fs.isValid()) m_dev->destroyShader(m_fs);
    m_psoTri = m_psoLine = {};
    m_layout = {};
    m_vs = m_fs = {};
    clear();
    m_dev = nullptr;
}

void DebugDraw::clear() {
    m_tris2d.clear();
    m_lines3d.clear();
}

void DebugDraw::pushTri(Vector<Vertex>& dst, Vertex a, Vertex b, Vertex c) {
    dst.pushBack(a);
    dst.pushBack(b);
    dst.pushBack(c);
}

f32 DebugDraw::textWidth(const char* str, f32 scale) {
    return static_cast<f32>(detail::fontWidth(str)) * scale;
}

void DebugDraw::text(f32 x, f32 y, f32 scale, u32 rgba, const char* str) {
    if (!str || !*str) {
        return;
    }
    // stb_easy_font: toi da ~270 quad moi ky tu la qua lon; thuc te < 16 quad. Cap phat theo do dai chuoi.
    const usize len = std::strlen(str);
    const usize quadBytes = 4 * 16;
    const usize need = (len * 16 + 16) * quadBytes;
    if (m_fontScratch.size() < need) {
        m_fontScratch.resize(need);
    }
    const int quads = detail::fontPrint(0.0f, 0.0f, str, m_fontScratch.data(), static_cast<int>(need));
    const u8* p = m_fontScratch.data();
    for (int q = 0; q < quads; ++q) {
        Vertex v[4];
        for (u32 k = 0; k < 4; ++k) {
            f32 xy[2];
            std::memcpy(xy, p + (static_cast<usize>(q) * 4 + k) * 16, sizeof(xy));
            v[k].pos = float3(x + xy[0] * scale, y + xy[1] * scale, 0.0f);
            v[k].color = rgba;
        }
        pushTri(m_tris2d, v[0], v[1], v[2]);
        pushTri(m_tris2d, v[0], v[2], v[3]);
    }
}

void DebugDraw::textf(f32 x, f32 y, f32 scale, u32 rgba, const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    text(x, y, scale, rgba, buf);
}

void DebugDraw::rect(f32 x, f32 y, f32 w, f32 h, u32 rgba) {
    const Vertex a{float3(x, y, 0.0f), rgba}, b{float3(x + w, y, 0.0f), rgba}, c{float3(x + w, y + h, 0.0f), rgba},
        d{float3(x, y + h, 0.0f), rgba};
    pushTri(m_tris2d, a, b, c);
    pushTri(m_tris2d, a, c, d);
}

void DebugDraw::line(float3 a, float3 b, u32 rgba) {
    m_lines3d.pushBack(Vertex{a, rgba});
    m_lines3d.pushBack(Vertex{b, rgba});
}

void DebugDraw::box(const AABB& b, u32 rgba) {
    float3 c[8];
    for (u32 i = 0; i < 8; ++i) {
        c[i] = float3((i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, (i & 4) ? b.max.z : b.min.z);
    }
    static const u8 edges[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7},
                                    {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (u32 e = 0; e < 12; ++e) {
        line(c[edges[e][0]], c[edges[e][1]], rgba);
    }
}

void DebugDraw::circle(float3 center, f32 radius, u32 rgba, u32 segments) {
    if (segments < 3) segments = 3;
    float3 prev = center + float3(radius, 0.0f, 0.0f);
    for (u32 i = 1; i <= segments; ++i) {
        const f32 a = static_cast<f32>(i) / static_cast<f32>(segments) * 2.0f * kPi;
        const float3 p = center + float3(te::cos(a) * radius, 0.0f, te::sin(a) * radius);
        line(prev, p, rgba);
        prev = p;
    }
}

void DebugDraw::capsule(float3 base, f32 radius, f32 height, u32 rgba) {
    const f32 top = height > 2.0f * radius ? height : 2.0f * radius;
    circle(base + float3(0.0f, radius, 0.0f), radius, rgba, 16);
    circle(base + float3(0.0f, top - radius, 0.0f), radius, rgba, 16);
    circle(base + float3(0.0f, top * 0.5f, 0.0f), radius, rgba, 16);
    for (u32 i = 0; i < 4; ++i) {
        const f32 a = static_cast<f32>(i) * 0.5f * kPi;
        const float3 off(te::cos(a) * radius, 0.0f, te::sin(a) * radius);
        line(base + off + float3(0.0f, radius, 0.0f), base + off + float3(0.0f, top - radius, 0.0f), rgba);
        // mu tren/duoi: 1 doan tu vong ngoai toi dinh
        line(base + off + float3(0.0f, top - radius, 0.0f), base + float3(0.0f, top, 0.0f), rgba);
        line(base + off + float3(0.0f, radius, 0.0f), base, rgba);
    }
}

void DebugDraw::path(Span<const float3> points, u32 rgba, f32 lift) {
    for (usize i = 1; i < points.size(); ++i) {
        line(points[i - 1] + float3(0.0f, lift, 0.0f), points[i] + float3(0.0f, lift, 0.0f), rgba);
    }
    for (usize i = 0; i < points.size(); ++i) {
        cross(points[i] + float3(0.0f, lift, 0.0f), 0.15f, rgba);
    }
}

void DebugDraw::cross(float3 p, f32 size, u32 rgba) {
    line(p - float3(size, 0.0f, 0.0f), p + float3(size, 0.0f, 0.0f), rgba);
    line(p - float3(0.0f, size, 0.0f), p + float3(0.0f, size, 0.0f), rgba);
    line(p - float3(0.0f, 0.0f, size), p + float3(0.0f, 0.0f, size), rgba);
}

void DebugDraw::render(const SceneRenderTarget& rt, const SceneCamera& cam) {
    m_stats = {};
    if (!m_dev || (m_tris2d.empty() && m_lines3d.empty())) {
        clear();
        return;
    }
    Slot& s = m_slots[m_slot];
    m_slot = (m_slot + 1) % static_cast<u32>(m_slots.size());
    // cat theo gioi han: uu tien duong 3D, roi chu
    u32 lineCount = static_cast<u32>(m_lines3d.size());
    if (lineCount > m_maxVertices) {
        m_stats.dropped += lineCount - m_maxVertices;
        lineCount = m_maxVertices & ~1u;
    }
    u32 triCount = static_cast<u32>(m_tris2d.size());
    if (lineCount + triCount > m_maxVertices) {
        m_stats.dropped += lineCount + triCount - m_maxVertices;
        triCount = (m_maxVertices - lineCount) / 3 * 3;
    }
    {
        auto* p = static_cast<Vertex*>(m_dev->mapBuffer(s.vb));
        if (lineCount) std::memcpy(p, m_lines3d.data(), static_cast<usize>(lineCount) * sizeof(Vertex));
        if (triCount) std::memcpy(p + lineCount, m_tris2d.data(), static_cast<usize>(triCount) * sizeof(Vertex));
        m_dev->unmapBuffer(s.vb);
    }
    {
        // 2D: pixel (goc trai tren, y xuong) -> NDC (y len), roi xoay man hinh
        const f32 w = static_cast<f32>(rt.width ? rt.width : 1u), h = static_cast<f32>(rt.height ? rt.height : 1u);
        DebugUbo u2d, u3d;
        u2d.transform = rt.preRotation * float4x4::orthographic(0.0f, w, h, 0.0f, -1.0f, 1.0f);
        u3d.transform = rt.preRotation * cam.proj * cam.view;
        auto* p = static_cast<u8*>(m_dev->mapBuffer(s.ubo));
        std::memcpy(p, &u2d, sizeof(u2d));
        std::memcpy(p + m_uboStride, &u3d, sizeof(u3d));
        m_dev->unmapBuffer(s.ubo);
    }
    CommandList* cmd = m_dev->beginCommandList();
    ColorAttachment ca;
    ca.texture = rt.color;
    ca.load = LoadOp::Load;
    ca.store = StoreOp::Store;
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.width = rt.width;
    rp.height = rt.height;
    rp.debugName = "debug_overlay";
    cmd->pushDebugGroup("debug_overlay");
    cmd->beginRenderPass(rp);
    cmd->setVertexBuffer(0, s.vb);
    if (lineCount) {
        cmd->setPipeline(m_psoLine);
        cmd->setBindGroup(0, s.group3d);
        cmd->draw(lineCount);
        ++m_stats.draws;
    }
    if (triCount) {
        cmd->setPipeline(m_psoTri);
        cmd->setBindGroup(0, s.group2d);
        cmd->draw(triCount, 1, lineCount);
        ++m_stats.draws;
    }
    cmd->endRenderPass();
    cmd->popDebugGroup();
    CommandList* lists[] = {cmd};
    m_dev->submit(Span<CommandList* const>(lists, 1));
    m_stats.vertices = lineCount + triCount;
    m_stats.lineVertices = lineCount;
    clear();
}

} // namespace te::renderer
