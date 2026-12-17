#include <te/renderer/scene_renderer.h>

#include <te/resource/asset_views.h>
#include <te/resource/texture_decode.h>

#include "compiled/scene_frag.glsl.h"
#include "compiled/scene_frag.msl.h"
#include "compiled/scene_frag.spv.h"
#include "compiled/scene_vert.glsl.h"
#include "compiled/scene_vert.msl.h"
#include "compiled/scene_vert.spv.h"

#include <algorithm>
#include <cstring>

namespace te::renderer {

using namespace te::rhi;
using namespace te::resource;

namespace {

struct FrameUbo {
    float4x4 viewProj;
    float4 cameraPos;
    float4 lightDir;
    float4 skyColor;
    float4 groundColor;
    float4 params;
};
struct MaterialUbo {
    float4 baseColor;
    float4 params; // x cutoff, y unlit, z noTexture, w splat
    float4 tiling; // splat: so lan lap moi lop
};
struct InstanceData {
    float4 world[3];
    float4 normal[3];
};
static_assert(sizeof(InstanceData) == 96);

constexpr u8 kVS = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Vertex));
constexpr u8 kFS = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment));

Span<const u8> pickShader(Backend b, Span<const u8> spv, Span<const u8> msl, Span<const u8> glsl) {
    return b == Backend::Metal ? msl : b == Backend::Gles3 ? glsl : spv;
}

struct Plane {
    float3 n;
    f32 d;
};

void extractFrustum(const float4x4& m, Plane out[6]) {
    const float4 r0 = m.row(0), r1 = m.row(1), r2 = m.row(2), r3 = m.row(3);
    const float4 p[6] = {r3 + r0, r3 - r0, r3 + r1, r3 - r1, r2, r3 - r2}; // reverse-Z: 0 <= z <= w
    for (u32 i = 0; i < 6; ++i) {
        const f32 len = length(float3(p[i].x, p[i].y, p[i].z));
        const f32 inv = len > 1e-12f ? 1.0f / len : 1.0f;
        out[i].n = float3(p[i].x, p[i].y, p[i].z) * inv;
        out[i].d = p[i].w * inv;
    }
}

bool aabbInFrustum(const Plane* planes, const AABB& b) {
    const float3 c = b.center(), e = b.extents();
    for (u32 i = 0; i < 6; ++i) {
        const Plane& pl = planes[i];
        const f32 r = e.x * abs(pl.n.x) + e.y * abs(pl.n.y) + e.z * abs(pl.n.z);
        if (dot(pl.n, c) + pl.d + r < 0.0f) {
            return false;
        }
    }
    return true;
}

u8 sortClassOf(MaterialTemplate t) {
    switch (t) {
    case MaterialTemplate::Opaque: return 0;
    case MaterialTemplate::AlphaTest: return 1;
    case MaterialTemplate::Unlit: return 2;
    default: return 3; // blend/additive
    }
}

} // namespace

SceneRenderer::~SceneRenderer() {
    if (m_initialized) {
        shutdown();
    }
}

bool SceneRenderer::init(Device* dev, ResourceSystem* res, const SceneRendererConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_dev = dev;
    m_res = res;
    m_cfg = cfg;
    const DeviceCaps& caps = dev->caps();

    ShaderDesc sd;
    sd.stage = ShaderStage::Vertex;
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_scene_vert_spv, k_scene_vert_spv_size),
                             Span<const u8>(k_scene_vert_msl, k_scene_vert_msl_size),
                             Span<const u8>(k_scene_vert_glsl, k_scene_vert_glsl_size));
    sd.debugName = "scene.vert";
    m_vs = dev->createShader(sd);
    sd.stage = ShaderStage::Fragment;
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_scene_frag_spv, k_scene_frag_spv_size),
                             Span<const u8>(k_scene_frag_msl, k_scene_frag_msl_size),
                             Span<const u8>(k_scene_frag_glsl, k_scene_frag_glsl_size));
    sd.debugName = "scene.frag";
    m_fs = dev->createShader(sd);
    if (!m_vs.isValid() || !m_fs.isValid()) {
        TE_LOG_ERROR("renderer", "Khong tao duoc shader scene");
        return false;
    }

    const BindGroupLayoutEntry frameEntries[] = {{0, BindingType::UniformBuffer, 1, static_cast<u8>(kVS | kFS)}};
    const BindGroupLayoutEntry materialEntries[] = {
        {0, BindingType::SampledTexture, 1, kFS}, {1, BindingType::Sampler, 1, kFS},
        {2, BindingType::UniformBuffer, 1, kFS},  {3, BindingType::SampledTexture, 1, kFS},
        {4, BindingType::SampledTexture, 1, kFS}, {5, BindingType::SampledTexture, 1, kFS},
        {6, BindingType::SampledTexture, 1, kFS}}; // 3..6: lop splat (terrain), white neu khong dung
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(frameEntries, 1);
    ld.debugName = "scene_set0_frame";
    m_frameLayout = dev->createBindGroupLayout(ld);
    ld.entries = Span<const BindGroupLayoutEntry>(materialEntries, 7);
    ld.debugName = "scene_set1_material";
    m_materialLayout = dev->createBindGroupLayout(ld);
    m_emptyLayout = dev->createBindGroupLayout(BindGroupLayoutDesc{});

    SamplerDesc smd;
    smd.minFilter = smd.magFilter = smd.mipFilter = Filter::Linear;
    smd.addressU = smd.addressV = AddressMode::Repeat;
    smd.maxAnisotropy = cfg.anisotropic ? 4.0f : 1.0f;
    m_sampler = dev->createSampler(smd);

    { // texture trang 1x1 cho material khong co texture
        TextureDesc td;
        td.width = td.height = 1;
        td.format = Format::RGBA8_UNORM;
        td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
        td.debugName = "white";
        m_whiteTexture = dev->createTexture(td);
        const u8 white[4] = {255, 255, 255, 255};
        BufferDesc bd;
        bd.size = 4;
        bd.usage = BufferUsage::TransferSrc;
        bd.memory = MemoryUsage::CpuToGpu;
        PendingUpload up;
        up.staging = dev->createBuffer(bd, Span<const u8>(white, 4));
        up.texture = m_whiteTexture;
        up.mipCount = 1;
        up.mipOffset[0] = 0;
        m_uploads.pushBack(up);
    }

    m_materialUboStride = alignUp(static_cast<u32>(sizeof(MaterialUbo)), caps.uniformBufferAlignment);
    m_slots.resize(cfg.framesInFlight);
    for (u32 i = 0; i < cfg.framesInFlight; ++i) {
        FrameSlot& s = m_slots[i];
        BufferDesc bd;
        bd.size = alignUp(static_cast<u64>(sizeof(FrameUbo)), static_cast<u64>(caps.uniformBufferAlignment));
        bd.usage = BufferUsage::Uniform;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "scene_frame_ubo";
        s.frameUbo = dev->createBuffer(bd);
        bd.size = static_cast<u64>(cfg.maxInstancesPerFrame) * sizeof(InstanceData);
        bd.usage = BufferUsage::Vertex;
        bd.debugName = "scene_instances";
        s.instanceBuffer = dev->createBuffer(bd);
        BindGroupEntry fe;
        fe.binding = 0;
        fe.buffer = s.frameUbo;
        fe.bufferRange = sizeof(FrameUbo);
        BindGroupDesc gd;
        gd.layout = m_frameLayout;
        gd.entries = Span<const BindGroupEntry>(&fe, 1);
        gd.debugName = "scene_frame";
        s.frameGroup = dev->createBindGroup(gd);
    }
    m_instanceScratch.resize(static_cast<usize>(cfg.maxInstancesPerFrame) * sizeof(InstanceData));
    m_initialized = true;
    return true;
}

void SceneRenderer::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_dev->waitIdle();
    unloadScene();
    for (usize i = 0; i < m_uploads.size(); ++i) {
        m_dev->destroyBuffer(m_uploads[i].staging);
    }
    m_uploads.clear();
    for (usize i = 0; i < m_slots.size(); ++i) {
        m_dev->destroyBindGroup(m_slots[i].frameGroup);
        m_dev->destroyBuffer(m_slots[i].frameUbo);
        m_dev->destroyBuffer(m_slots[i].instanceBuffer);
    }
    m_slots.clear();
    m_dev->destroyTexture(m_whiteTexture);
    m_dev->destroySampler(m_sampler);
    m_dev->destroyBindGroupLayout(m_frameLayout);
    m_dev->destroyBindGroupLayout(m_materialLayout);
    m_dev->destroyBindGroupLayout(m_emptyLayout);
    m_dev->destroyShader(m_vs);
    m_dev->destroyShader(m_fs);
    m_initialized = false;
    m_dev = nullptr;
}

// ---------------------------------------------------------------------------
// Nap tai nguyen
// ---------------------------------------------------------------------------
u32 SceneRenderer::getOrLoadTexture(AssetId id) {
    if (const u32* i = m_textureIndex.find(id)) {
        return *i;
    }
    Vector<u8> blob(systemAllocator(), MemTag::Renderer);
    if (!m_res->loadBlob(id, blob, AssetType::Texture)) {
        return ~0u;
    }
    const TextureView tv = TextureView::parse(blob.span());
    if (!tv.valid()) {
        TE_LOG_WARN("renderer", "texture %016llx hong", static_cast<unsigned long long>(id));
        return ~0u;
    }
    const TextureHeader& h = *tv.header;
    Format fmt = static_cast<Format>(h.format);
    // Nguon upload: blob goc (mip lien tiep tu mipOffset[0]) hoac RGBA8 giai nen phan mem khi GPU khong co ASTC.
    const u8* srcData = blob.data() + h.mipOffset[0];
    u32 srcMipOffset[kTextureMaxMips];
    u32 srcBytes = h.mipOffset[h.mipCount - 1] + h.mipSize[h.mipCount - 1] - h.mipOffset[0];
    for (u32 m = 0; m < h.mipCount; ++m) {
        srcMipOffset[m] = h.mipOffset[m] - h.mipOffset[0];
    }
    Vector<u8> decoded(systemAllocator(), MemTag::Renderer);
    if (isCompressedFormat(fmt) && !deviceSupportsFormat(m_dev->caps(), fmt)) {
        const bool astc = fmt >= Format::ASTC_4x4_UNORM && fmt <= Format::ASTC_8x8_SRGB;
        if (!astc || !resource::hasAstcDecoder()) {
            TE_LOG_WARN("renderer", "texture %016llx format %u: GPU khong ho tro, khong co decoder -> bo",
                        static_cast<unsigned long long>(id), static_cast<unsigned>(fmt));
            return ~0u;
        }
        u32 bw, bh, bb;
        formatBlockInfo(fmt, bw, bh, bb);
        const bool srgb = isSrgbFormat(fmt);
        u32 total = 0;
        for (u32 m = 0; m < h.mipCount; ++m) {
            const u32 w = h.width >> m ? h.width >> m : 1u, hh = h.height >> m ? h.height >> m : 1u;
            srcMipOffset[m] = total;
            total = alignUp(total + w * hh * 4u, 16u);
        }
        decoded.resize(total);
        for (u32 m = 0; m < h.mipCount; ++m) {
            const u32 w = h.width >> m ? h.width >> m : 1u, hh = h.height >> m ? h.height >> m : 1u;
            const Span<const u8> mip = tv.mip(m);
            if (!resource::decodeAstcMip(bw, bh, srgb, mip.data(), mip.size(), w, hh, decoded.data() + srcMipOffset[m])) {
                TE_LOG_WARN("renderer", "texture %016llx: giai nen ASTC mip %u loi", static_cast<unsigned long long>(id), m);
                return ~0u;
            }
        }
        if (m_stats.texturesDecoded == 0) {
            TE_LOG_INFO("renderer", "GPU khong ho tro ASTC -> giai nen phan mem sang RGBA8 (desktop dev; VRAM x%u)", bw * bh * 4 / 16);
        }
        ++m_stats.texturesDecoded;
        fmt = srgb ? Format::RGBA8_SRGB : Format::RGBA8_UNORM;
        srcData = decoded.data();
        srcBytes = total;
    }
    TextureDesc td;
    td.width = h.width;
    td.height = h.height;
    td.mipLevels = h.mipCount;
    td.format = fmt;
    td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
    td.debugName = "scene_tex";
    GpuTexture gt;
    gt.tex = m_dev->createTexture(td);
    gt.width = h.width;
    gt.height = h.height;
    gt.mips = h.mipCount;
    if (!gt.tex.isValid()) {
        return ~0u;
    }
    // staging: copy toan bo vung mip (lien tiep) de giu offset tuong doi
    BufferDesc bd;
    bd.size = srcBytes;
    bd.usage = BufferUsage::TransferSrc;
    bd.memory = MemoryUsage::CpuToGpu;
    bd.debugName = "scene_tex_staging";
    PendingUpload up;
    up.staging = m_dev->createBuffer(bd, Span<const u8>(srcData, srcBytes));
    up.texture = gt.tex;
    up.mipCount = h.mipCount;
    for (u32 m = 0; m < h.mipCount; ++m) {
        up.mipOffset[m] = srcMipOffset[m];
    }
    m_uploads.pushBack(up);
    m_textures.pushBack(gt);
    const u32 idx = static_cast<u32>(m_textures.size() - 1);
    m_textureIndex.insert(id, idx);
    m_stats.gpuTextureBytes += srcBytes;
    return idx;
}

u32 SceneRenderer::getOrLoadMesh(AssetId id) {
    if (const u32* i = m_meshIndex.find(id)) {
        return *i;
    }
    Vector<u8> blob(systemAllocator(), MemTag::Renderer);
    if (!m_res->loadBlob(id, blob, AssetType::Mesh)) {
        return ~0u;
    }
    const MeshView mv = MeshView::parse(blob.span());
    if (!mv.valid()) {
        TE_LOG_WARN("renderer", "mesh %016llx hong", static_cast<unsigned long long>(id));
        return ~0u;
    }
    const MeshHeader& h = *mv.header;
    GpuMesh gm;
    BufferDesc bd;
    bd.size = mv.vertexData().size();
    bd.usage = BufferUsage::Vertex | BufferUsage::TransferDst;
    bd.debugName = "scene_vb";
    gm.vb = m_dev->createBuffer(bd, mv.vertexData());
    bd.size = mv.indexData().size();
    bd.usage = BufferUsage::Index | BufferUsage::TransferDst;
    bd.debugName = "scene_ib";
    gm.ib = m_dev->createBuffer(bd, mv.indexData());
    gm.indexFormat = (h.header.flags & MeshFlag_Index32) ? IndexFormat::U32 : IndexFormat::U16;
    gm.vertexStride = h.vertexStride;
    gm.lodCount = h.lodCount;
    for (u32 l = 0; l < h.lodCount; ++l) {
        gm.lods[l] = h.lods[l];
    }
    gm.posOffset = h.posOffset;
    gm.posScale = h.posScale;
    gm.boundsRadius = length(h.bounds.extents());
    m_meshes.pushBack(gm);
    const u32 idx = static_cast<u32>(m_meshes.size() - 1);
    m_meshIndex.insert(id, idx);
    m_stats.gpuVertexBytes += mv.vertexData().size();
    m_stats.gpuIndexBytes += mv.indexData().size();
    return idx;
}

u32 SceneRenderer::getOrLoadMaterial(AssetId id) {
    if (const u32* i = m_materialIndex.find(id)) {
        return *i;
    }
    Vector<u8> blob(systemAllocator(), MemTag::Renderer);
    MaterialHeader mh; // mac dinh neu thieu
    mh.header.type = static_cast<u16>(AssetType::Material);
    if (m_res->loadBlob(id, blob, AssetType::Material)) {
        const MaterialView v = MaterialView::parse(blob.span());
        if (v.valid()) {
            mh = *v.header;
        }
    } else {
        TE_LOG_WARN("renderer", "material %016llx thieu -> mac dinh", static_cast<unsigned long long>(id));
    }
    GpuMaterial gm;
    gm.tmpl = static_cast<MaterialTemplate>(mh.templateId);
    gm.doubleSided = (mh.header.flags & MaterialFlag_DoubleSided) != 0;
    gm.depthWrite = (mh.header.flags & MaterialFlag_NoDepthWrite) == 0;
    gm.sortClass = sortClassOf(gm.tmpl);
    u32 texIdx = ~0u;
    if (mh.baseColorTexture != kInvalidAssetId) {
        texIdx = getOrLoadTexture(mh.baseColorTexture);
    }
    const bool splat = (mh.header.flags & MaterialFlag_Splat) != 0 && texIdx != ~0u;
    u32 layerIdx[kMaterialMaxLayers] = {~0u, ~0u, ~0u, ~0u};
    if (splat) {
        for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
            if (mh.layerTextures[k] != kInvalidAssetId) {
                layerIdx[k] = getOrLoadTexture(mh.layerTextures[k]);
            }
        }
    }
    const bool alphaTest = gm.tmpl == MaterialTemplate::AlphaTest || (mh.header.flags & MaterialFlag_AlphaTest) != 0;
    MaterialUbo ubo;
    ubo.baseColor = mh.baseColor;
    ubo.params = float4(alphaTest ? (mh.alphaCutoff > 0.0f ? mh.alphaCutoff : 0.5f) : 0.0f,
                        gm.tmpl == MaterialTemplate::Unlit || gm.tmpl == MaterialTemplate::Additive ? 1.0f : 0.0f,
                        texIdx == ~0u ? 1.0f : 0.0f, splat ? 1.0f : 0.0f);
    ubo.tiling = mh.layerTiling;
    BufferDesc bd;
    bd.size = m_materialUboStride;
    bd.usage = BufferUsage::Uniform | BufferUsage::TransferDst;
    bd.debugName = "scene_material_ubo";
    gm.ubo = m_dev->createBuffer(bd, Span<const u8>(reinterpret_cast<const u8*>(&ubo), sizeof(ubo)));
    BindGroupEntry e[7];
    e[0].binding = 0;
    e[0].texture = texIdx == ~0u ? m_whiteTexture : m_textures[texIdx].tex;
    e[1].binding = 1;
    e[1].sampler = m_sampler;
    e[2].binding = 2;
    e[2].buffer = gm.ubo;
    e[2].bufferRange = sizeof(MaterialUbo);
    for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
        e[3 + k].binding = 3 + k;
        e[3 + k].texture = layerIdx[k] == ~0u ? m_whiteTexture : m_textures[layerIdx[k]].tex;
    }
    BindGroupDesc gd;
    gd.layout = m_materialLayout;
    gd.entries = Span<const BindGroupEntry>(e, 7);
    gd.debugName = mh.name;
    gm.group = m_dev->createBindGroup(gd);
    m_materials.pushBack(gm);
    const u32 idx = static_cast<u32>(m_materials.size() - 1);
    m_materialIndex.insert(id, idx);
    return idx;
}

PipelineHandle SceneRenderer::getPipeline(const GpuMaterial& mat, u32 vertexStride, bool sky) {
    PipelineKey key;
    const bool depthWrite = mat.depthWrite && !sky;
    const bool doubleSided = mat.doubleSided || sky;
    key.value = static_cast<u32>(mat.tmpl) | (doubleSided ? 1u << 8 : 0u) | (depthWrite ? 1u << 9 : 0u) |
                (sky ? 1u << 10 : 0u) | (vertexStride << 16);
    for (usize i = 0; i < m_pipelineKeys.size(); ++i) {
        if (m_pipelineKeys[i] == key) {
            return m_pipelines[i];
        }
    }
    const DeviceCaps& caps = m_dev->caps();
    const VertexBinding bindings[] = {{vertexStride, false}, {static_cast<u32>(sizeof(InstanceData)), true}};
    const VertexAttribute attrs[] = {
        {0, 0, Format::RGBA16_SNORM, 0},      {1, 0, Format::RG16_SNORM, 8},        {2, 0, Format::RG16_FLOAT_VERTEX, 12},
        {3, 1, Format::RGBA32_FLOAT, 0},      {4, 1, Format::RGBA32_FLOAT, 16},     {5, 1, Format::RGBA32_FLOAT, 32},
        {6, 1, Format::RGBA32_FLOAT, 48},     {7, 1, Format::RGBA32_FLOAT, 64},     {8, 1, Format::RGBA32_FLOAT, 80},
    };
    const BindGroupLayoutHandle layouts[] = {m_frameLayout, m_materialLayout};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    switch (mat.tmpl) {
    case MaterialTemplate::AlphaBlend:
        ct.blendEnable = true;
        ct.srcColor = BlendFactor::SrcAlpha;
        ct.dstColor = BlendFactor::OneMinusSrcAlpha;
        ct.srcAlpha = BlendFactor::One;
        ct.dstAlpha = BlendFactor::OneMinusSrcAlpha;
        break;
    case MaterialTemplate::Additive:
        ct.blendEnable = true;
        ct.srcColor = BlendFactor::SrcAlpha;
        ct.dstColor = BlendFactor::One;
        ct.srcAlpha = BlendFactor::Zero;
        ct.dstAlpha = BlendFactor::One;
        break;
    default: break;
    }
    RenderPipelineDesc pd;
    pd.vertex = m_vs;
    pd.fragment = m_fs;
    pd.vertexBindings = Span<const VertexBinding>(bindings, 2);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, 9);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 2);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::D32_FLOAT;
    pd.depthStencil.depthTest = true;
    pd.depthStencil.depthWrite = depthWrite;
    pd.depthStencil.depthCompare = CompareOp::GreaterEqual;
    pd.cullMode = doubleSided ? CullMode::None : CullMode::Back;
    pd.frontFace = FrontFace::CCW;
    pd.debugName = materialTemplateName(mat.tmpl);
    const PipelineHandle pso = m_dev->createRenderPipeline(pd);
    if (!pso.isValid()) {
        TE_LOG_ERROR("renderer", "Khong tao duoc pipeline %s", pd.debugName);
    }
    m_pipelines.pushBack(pso);
    m_pipelineKeys.pushBack(key);
    m_stats.pipelines = static_cast<u32>(m_pipelines.size());
    return pso;
}

bool SceneRenderer::loadScene(AssetId sceneId) {
    TE_ASSERT(m_initialized);
    unloadScene();
    Stopwatch sw;
    Vector<u8> blob(systemAllocator(), MemTag::Renderer);
    if (!m_res->loadBlob(sceneId, blob, AssetType::Scene)) {
        return false;
    }
    const SceneView sv = SceneView::parse(blob.span());
    if (!sv.valid()) {
        TE_LOG_ERROR("renderer", "scene %016llx hong", static_cast<unsigned long long>(sceneId));
        return false;
    }
    const Span<const SceneNode> nodes = sv.nodes();
    Vector<float3x4> world(systemAllocator(), MemTag::Renderer);
    world.resize(nodes.size());
    for (usize i = 0; i < nodes.size(); ++i) {
        const SceneNode& n = nodes[i];
        world[i] = (n.parent == kSceneNoParent || n.parent >= i) ? n.local : world[n.parent] * n.local;
    }
    const Span<const SceneRenderable> rends = sv.renderables();
    m_renderables.reserve(rends.size());
    u32 missing = 0;
    for (usize i = 0; i < rends.size(); ++i) {
        const SceneRenderable& r = rends[i];
        const u32 mesh = getOrLoadMesh(r.mesh);
        if (mesh == ~0u || r.node >= nodes.size()) {
            ++missing;
            continue;
        }
        const u32 mat = getOrLoadMaterial(r.material);
        const GpuMesh& gm = m_meshes[mesh];
        Renderable out;
        out.mesh = mesh;
        out.material = mat;
        // world * dequant: dequant = translate(posOffset) * scale(posScale)
        const float3x4 dequant{{gm.posScale.x, 0, 0, gm.posOffset.x},
                               {0, gm.posScale.y, 0, gm.posOffset.y},
                               {0, 0, gm.posScale.z, gm.posOffset.z}};
        out.world = world[r.node] * dequant;
        out.normal = normalMatrix(world[r.node]);
        out.bounds = r.worldBounds;
        out.sky = (r.flags & SceneRenderableFlag_Sky) != 0;
        m_renderables.pushBack(out);
    }
    m_sceneBounds = sv.header->bounds;
    if (!m_sceneBounds.isValid()) {
        m_sceneBounds = AABB(float3(-1, -1, -1), float3(1, 1, 1));
    }
    m_sceneLoaded = true;
    m_stats.renderables = static_cast<u32>(m_renderables.size());
    m_stats.meshes = static_cast<u32>(m_meshes.size());
    m_stats.textures = static_cast<u32>(m_textures.size());
    m_stats.materials = static_cast<u32>(m_materials.size());
    TE_LOG_INFO("renderer",
                "scene: %u renderable (%u thieu mesh), %u mesh, %u material, %u texture, vb %.1f MB ib %.1f MB tex "
                "%.1f MB, %.0f ms",
                m_stats.renderables, missing, m_stats.meshes, m_stats.materials, m_stats.textures,
                static_cast<double>(m_stats.gpuVertexBytes) / 1e6, static_cast<double>(m_stats.gpuIndexBytes) / 1e6,
                static_cast<double>(m_stats.gpuTextureBytes) / 1e6, sw.elapsedMs());
    return true;
}

void SceneRenderer::destroyGpuResources() {
    for (usize i = 0; i < m_uploads.size(); ++i) {
        m_dev->destroyBuffer(m_uploads[i].staging);
    }
    m_uploads.clear();
    for (usize i = 0; i < m_materials.size(); ++i) {
        m_dev->destroyBindGroup(m_materials[i].group);
        m_dev->destroyBuffer(m_materials[i].ubo);
    }
    for (usize i = 0; i < m_meshes.size(); ++i) {
        m_dev->destroyBuffer(m_meshes[i].vb);
        m_dev->destroyBuffer(m_meshes[i].ib);
    }
    for (usize i = 0; i < m_textures.size(); ++i) {
        m_dev->destroyTexture(m_textures[i].tex);
    }
    for (usize i = 0; i < m_pipelines.size(); ++i) {
        m_dev->destroyPipeline(m_pipelines[i]);
    }
    m_materials.clear();
    m_meshes.clear();
    m_textures.clear();
    m_pipelines.clear();
    m_pipelineKeys.clear();
    m_materialIndex.clear();
    m_meshIndex.clear();
    m_textureIndex.clear();
}

void SceneRenderer::unloadScene() {
    if (!m_sceneLoaded && m_renderables.empty()) {
        return;
    }
    m_dev->waitIdle();
    destroyGpuResources();
    m_renderables.clear();
    m_items.clear();
    m_sceneBounds = AABB();
    m_sceneLoaded = false;
    m_stats = SceneRenderStats{};
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------
void SceneRenderer::cullAndSort(const SceneCamera& cam, const float4x4& viewProj) {
    Plane planes[6];
    extractFrustum(viewProj, planes);
    m_items.clear();
    for (u32 l = 0; l < kMeshMaxLods; ++l) {
        m_stats.lodHistogram[l] = 0;
    }
    const f32 tanHalf = cam.tanHalfFovY > 1e-4f ? cam.tanHalfFovY : 0.5f;
    for (usize i = 0; i < m_renderables.size(); ++i) {
        const Renderable& r = m_renderables[i];
        const GpuMesh& gm = m_meshes[r.mesh];
        const GpuMaterial& mat = m_materials[r.material];
        if (r.sky) {
            // Bau troi: luon thay (bao quanh camera), lop 2 sau opaque/alpha test, dome truoc sao/billboard.
            const u64 order = mat.tmpl == MaterialTemplate::Unlit || mat.tmpl == MaterialTemplate::Opaque ? 0u
                              : mat.tmpl == MaterialTemplate::AlphaTest                                   ? 1u
                              : mat.tmpl == MaterialTemplate::AlphaBlend                                  ? 2u
                                                                                                          : 3u;
            const u64 key = (2ull << 62) | (order << 58) | (static_cast<u64>(r.material & 0xFFFFu) << 40) |
                            (static_cast<u64>(r.mesh & 0xFFFFu) << 24);
            m_items.pushBack(DrawItem{key, static_cast<u32>(i), 0});
            ++m_stats.lodHistogram[0];
            continue;
        }
        if (!aabbInFrustum(planes, r.bounds)) {
            continue;
        }
        const f32 dist = length(r.bounds.center() - cam.position);
        u32 lod = 0;
        if (gm.lodCount > 1) {
            const f32 radius = length(r.bounds.extents());
            const f32 screen = dist > 1e-3f ? radius / (dist * tanHalf) : 10.0f;
            while (lod + 1 < gm.lodCount && screen < gm.lods[lod].screenSize) {
                ++lod;
            }
        }
        ++m_stats.lodHistogram[lod];
        u64 key = static_cast<u64>(mat.sortClass) << 62;
        if (mat.sortClass == 3) {
            // blend: xa -> gan
            const u32 q = static_cast<u32>(min(dist * 16.0f, 16777215.0f));
            key |= static_cast<u64>(0xFFFFFFu - q) << 38;
            key |= (static_cast<u64>(r.material & 0xFFFFu) << 22) | (static_cast<u64>(r.mesh & 0xFFFFu) << 6) |
                   (static_cast<u64>(lod) << 4);
        } else {
            key |= (static_cast<u64>(r.material & 0xFFFFu) << 40) | (static_cast<u64>(r.mesh & 0xFFFFu) << 24) |
                   (static_cast<u64>(lod) << 22);
        }
        m_items.pushBack(DrawItem{key, static_cast<u32>(i), lod});
    }
    std::sort(m_items.data(), m_items.data() + m_items.size(),
              [](const DrawItem& a, const DrawItem& b) { return a.key < b.key; });
    m_stats.visible = static_cast<u32>(m_items.size());
}

void SceneRenderer::render(const SceneRenderTarget& rt, const SceneCamera& cam, const SceneLighting& light,
                           f32 timeSec) {
    TE_ASSERT(m_initialized);
    Device* dev = m_dev;
    FrameSlot& slot = m_slots[m_slot];
    const float4x4 viewProj = rt.preRotation * cam.proj * cam.view;

    Stopwatch sw;
    cullAndSort(cam, cam.proj * cam.view); // cull theo frustum chua xoay (xoay chi doi huong man hinh)
    m_stats.cullMs = sw.elapsedMs();
    sw.reset();

    // frame UBO
    {
        FrameUbo fu;
        fu.viewProj = viewProj;
        fu.cameraPos = float4(cam.position, 0.0f);
        fu.lightDir = float4(normalize(light.lightDir), light.lightIntensity);
        fu.skyColor = float4(light.skyColor, light.ambientScale);
        fu.groundColor = float4(light.groundColor, 0.0f);
        fu.params = float4(timeSec, 0, 0, 0);
        void* p = dev->mapBuffer(slot.frameUbo);
        std::memcpy(p, &fu, sizeof(fu));
        dev->unmapBuffer(slot.frameUbo);
    }

    // instance data theo thu tu da sort; gop draw
    struct Batch {
        u32 firstInstance, instanceCount, mesh, material, lod;
        bool sky;
    };
    Vector<Batch> batches(systemAllocator(), MemTag::Renderer);
    batches.reserve(m_items.size());
    u32 instanceCount = 0;
    const u32 maxInst = m_cfg.maxInstancesPerFrame;
    auto* inst = reinterpret_cast<InstanceData*>(m_instanceScratch.data());
    for (usize i = 0; i < m_items.size() && instanceCount < maxInst; ++i) {
        const DrawItem& it = m_items[i];
        const Renderable& r = m_renderables[it.renderable];
        if (!batches.empty()) {
            Batch& b = batches[batches.size() - 1];
            if (b.mesh == r.mesh && b.material == r.material && b.lod == it.lod && b.sky == r.sky) {
                ++b.instanceCount;
            } else {
                batches.pushBack(Batch{instanceCount, 1, r.mesh, r.material, it.lod, r.sky});
            }
        } else {
            batches.pushBack(Batch{instanceCount, 1, r.mesh, r.material, it.lod, r.sky});
        }
        InstanceData& d = inst[instanceCount++];
        d.world[0] = r.world.r[0];
        d.world[1] = r.world.r[1];
        d.world[2] = r.world.r[2];
        d.normal[0] = r.normal.r[0];
        d.normal[1] = r.normal.r[1];
        d.normal[2] = r.normal.r[2];
        if (r.sky) { // di theo camera (skybox Unity la camera-relative); shader ep depth = xa vo cuc
            d.world[0].w += cam.position.x;
            d.world[1].w += cam.position.y;
            d.world[2].w += cam.position.z;
            d.normal[0].w = 1.0f;
        } else {
            d.normal[0].w = 0.0f;
        }
    }
    if (instanceCount) {
        void* p = dev->mapBuffer(slot.instanceBuffer);
        std::memcpy(p, m_instanceScratch.data(), static_cast<usize>(instanceCount) * sizeof(InstanceData));
        dev->unmapBuffer(slot.instanceBuffer);
    }

    CommandList* cmd = dev->beginCommandList();
    if (!m_uploads.empty()) {
        cmd->pushDebugGroup("scene_upload");
        for (usize i = 0; i < m_uploads.size(); ++i) {
            const PendingUpload& up = m_uploads[i];
            for (u32 m = 0; m < up.mipCount; ++m) {
                cmd->copyBufferToTexture(up.staging, up.mipOffset[m], up.texture, m, 0);
            }
            dev->destroyBuffer(up.staging); // backend xoa tre theo fence
        }
        m_uploads.clear();
        cmd->popDebugGroup();
    }

    ColorAttachment ca;
    ca.texture = rt.color;
    ca.load = LoadOp::Clear;
    ca.store = StoreOp::Store;
    for (u32 i = 0; i < 4; ++i) {
        ca.clear.color[i] = light.clearColor[i];
    }
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.depth.texture = rt.depth;
    rp.depth.load = LoadOp::Clear;
    rp.depth.store = StoreOp::DontCare;
    rp.depth.clear.depth = 0.0f;
    rp.width = rt.width;
    rp.height = rt.height;
    rp.debugName = "scene_main";
    cmd->pushDebugGroup("scene");
    cmd->beginRenderPass(rp);
    PipelineHandle curPso;
    u32 curMat = ~0u, curMesh = ~0u;
    u32 draws = 0, skyDraws = 0;
    u64 tris = 0;
    for (usize i = 0; i < batches.size(); ++i) {
        const Batch& b = batches[i];
        const GpuMesh& gm = m_meshes[b.mesh];
        const GpuMaterial& mat = m_materials[b.material];
        const PipelineHandle pso = getPipeline(mat, gm.vertexStride, b.sky);
        if (!pso.isValid()) {
            continue;
        }
        if (!(pso == curPso)) {
            cmd->setPipeline(pso);
            curPso = pso;
            cmd->setBindGroup(0, slot.frameGroup); // sau setPipeline (Vulkan can pipeline layout)
            curMat = ~0u;
        }
        if (b.material != curMat) {
            cmd->setBindGroup(1, mat.group);
            curMat = b.material;
        }
        if (b.mesh != curMesh) {
            cmd->setVertexBuffer(0, gm.vb);
            cmd->setIndexBuffer(gm.ib, gm.indexFormat);
            curMesh = b.mesh;
        }
        cmd->setVertexBuffer(1, slot.instanceBuffer, static_cast<u64>(b.firstInstance) * sizeof(InstanceData));
        const MeshLod& lod = gm.lods[b.lod];
        cmd->drawIndexed(lod.indexCount, b.instanceCount, lod.indexOffset, 0, 0);
        ++draws;
        skyDraws += b.sky ? 1u : 0u;
        tris += static_cast<u64>(lod.indexCount / 3) * b.instanceCount;
    }
    cmd->endRenderPass();
    cmd->popDebugGroup();
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
    m_stats.drawCalls = draws;
    m_stats.skyDraws = skyDraws;
    m_stats.instances = instanceCount;
    m_stats.triangles = tris;
    m_stats.recordMs = sw.elapsedMs();
    m_slot = (m_slot + 1) % static_cast<u32>(m_slots.size());
}

} // namespace te::renderer
